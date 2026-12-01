// Wesker's and Jill's moves on the players (user, 2026-10-21: an RE7-style parry with Wesker's guard, an RE6-style parry
// with Chris's counter on him, a throw parry with Jill's throw, an automatic dodge like his). Research in MODLOG (Jill &
// Wesker fight): his motions are in pawn\em\em80\motion\em80 (guard 0x74, dodges 0x13 / 0x14 / 0x17 / 0x18 / 0x19 / 0x26
// / 0x28, sidestep 0x07) and the player's in his events pawn\em\em80\motion\em80_pl (the counter 0x01), both in
// Image\Archive\uEm80.arc; Jill's throw is the player's pawn\em\em83\motion\em83evt 0x01 (Image\Archive\uEm83.arc).
// Their skeletons share the body joints with the players'.
// A move: the lists are installed in player 1's free motion banks 0xC / 0xD / 0xE (uModel::SetMotionList RVA 0x1CCDD0,
// thiscall(list, slot)), a carrier action is requested (pl_act_emotion 0x81: plays one motion on layer 0, ends with it)
// and its layer 0 motion is replaced (the actor SetMotion hook of swaps.cpp asks WeskerMoveMotion) by the move's.
// First step: a test action (diag.wesker_move_test) playing the slider's move, to see them on Chris.
#include "common/arc.hpp"
#include "common/i18n.hpp"
#include "common/actors.hpp"
#include "common/features.hpp"
#include "common/game.hpp"
#include "common/log.hpp"
#include "common/mem.hpp"
#include "common/wav.hpp"
#include "features/melee_tuning.hpp"
#include "features/env_exec.hpp"
#include "features/settings_rows.hpp"

#include <windows.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <mutex>
#include <cmath>
#include <cstring>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

namespace features {
bool LoadWeaponArchive(const char* name);  // inventory.cpp: Image\Archive\<name>, kept loaded
bool ParryFromInventoryKnife();              // parry.cpp: the last knife parry's press was the normal aim's, an inventory knife in hand
uint32_t PlayerHeldGrid(uintptr_t player);   // inventory.cpp: the grid of the item in hand (9: the sheath's)
bool NewWeaponAxes();                       // new_weapons.cpp: the shared ids 0x0118 / 0x0128 are RE9's axes (else two RE4 Remake knives)
bool EnsureSetMotionHook();                 // swaps.cpp
bool EnsurePlayerVoiceHook();               // player.cpp: Player::PlayVoice (the borrowed moves' speech skipped)
bool Player1RunHeld();                      // movement.cpp: the run button held
bool DyingActionsAllowed();                  // dying.cpp: "Actions en étant mourant"
bool StaminaAllows();                       // stamina.cpp: the red arc not filling
bool StaminaAllowsRe6Dodge();               // stamina.cpp: RE6's dodges, refused while the red arc fills only in strict mode
void StaminaSpendRe6Counter();              // stamina.cpp: the RE6 parry's counter
int Re6CounterDamage();                     // parry.cpp: the RE6 counter's blow, before the table
void StaminaSpend();                        // stamina.cpp: a free melee move started
void StaminaSpendDodge(float cost);         // stamina.cpp: a dodge started (its option's cost, "Endurance stricte")
DWORD StaminaLastSpendTick();               // stamina.cpp: the last payment's time
bool StaminaRefund(DWORD tick);             // stamina.cpp: that payment given back (a move cut before its blow)
int16_t LinWeskerDamage(uintptr_t enemy, int16_t amount);  // wesker_boss.cpp: his damage scaled
bool UsePadMaskForGroundRoll(bool on);      // movement.cpp: the pad's real run bit read
bool EnsurePlayerRequestHook();             // action_log.cpp
bool WeskerKeepsHealth(uintptr_t enemy);    // wesker_boss.cpp: "Wesker n'abandonne jamais"
int JillDeviceMeleeDamage(uintptr_t enemy);                      // jill_device.cpp: 0 = her health
bool JillKeepsHealth(uintptr_t enemy);                           // jill_device.cpp: "Figer la vie de Jill"
void DamageJillDevice(uintptr_t jill, int damage, const char* by);  // jill_device.cpp
bool BetaBackThrowOn();                     // beta_anims.cpp: "Projection de dos (animation beta)"
bool SetKnifeGrabEscape(bool on);           // licker.cpp: "Désaisie au couteau (Leon, RE4 Remake)"
bool ExecutionerLike(uintptr_t enemy);      // licker.cpp: the Executioner (uEm20) or the axe man (uEm27)
bool PlayKnifeTongueEscape();               // swaps.cpp: the partner's knife cut of a licker's tongue, on player 1
void TickKnifeGrabEscape(float wear);       // licker.cpp: its prompt and press
bool KnifeGrabEscapeRecent();               // licker.cpp: a knife escape asked or made within 2 s
uint32_t ForeignMotion(int which, uint16_t index);  // re6_motions.cpp: RE4's lists put in player 1's own
void* Re6MeleeList(uint32_t& count);                // re6_motions.cpp: the RE6 melee test bank, loaded whole
uint32_t Re6MeleeEntry(uint16_t index);             // re6_motions.cpp: a motion entry of re6_melee.lmt (0: none)
bool Player1Sprinting();                            // movement.cpp: the trainer's sprint running
int Player1CharacterIndex();                        // swaps.cpp: 0 Chris, 1 Sheva, 2 Jill, 3 Wesker, 4 Josh, 5 Excella...
bool Re6MeleeFireHeld();                            // quick_knife.cpp: the attack key out of any aim
bool Re6MeleePromptShown();                         // quick_knife.cpp: a game melee prompt on screen
bool PressShownMeleePrompt();                       // quick_knife.cpp: presses the melee prompt shown
bool Re6MeleeFireHeld();                            // quick_knife.cpp: the attack key held out of aim
bool GameButtonHeld(int button, int pad);           // quick_knife.cpp: a game button held (pad -1: the keyboard)
bool Player1AimHeld(bool knifeToo);                 // movement.cpp: the aim held, the pad's too (its held mask)
int Player1Pad();                                   // movement.cpp: player 1's pad index
bool RealKnifeAimHeld();                            // quick_knife.cpp: the knife aim's key really held
bool Re6LocomotionOn();                             // movement.cpp: "Déplacement selon la direction (RE6)" on
bool AttackKeyTakenElsewhere();                     // quick_knife.cpp: another option plays the attack key out of aim
bool Re6OnGround();                                 // below: RE6's ground, no trainer move
uint32_t Re4rCrouchMotion(uint16_t index, bool quiet);  // re6_motions.cpp: re4r_crouch.lmt on player 1
uint32_t TacticalReloadMotion(uint16_t index, bool quiet);  // re6_motions.cpp: tactical_reloads.lmt on player 1
uint32_t ClimbMotion(uint16_t index, bool quiet);  // re6_motions.cpp: re4r_ndesu_climb.lmt on player 1 (the climb on the kneeling Ndesu)
uint32_t Re9Motion(uint16_t index, bool quiet);    // re6_motions.cpp: re9_leon_moves.lmt on player 1 (RE9's moves, RE4 remake's kicks)
void* Re9MovesList(uint32_t& count);              // re6_motions.cpp: re9_leon_moves.lmt as a bank of its own
void* Re4rGrabMovesList(uint32_t& count);         // re6_motions.cpp: re4r_leon_grab_moves.lmt as a bank of its own
uint32_t Re9MotionCount();                         // re6_motions.cpp: its motions (0 when it cannot load)
void NextLegBlend(float frames);                         // movement.cpp: the leg layer's next change blended longer
void LegMirrorFlip(bool on);                             // movement.cpp: the ground legs' motion mirrored on top
void LegLayerPrime(uintptr_t p);                         // movement.cpp: the leg layer's motion set again at its frame at once
bool IsMajiniEnemy(uintptr_t enemy);                 // parry.cpp
bool IsKnifeItem(uint16_t id);                       // inventory.cpp
void SetWeaponJointUnit(uintptr_t unit, int index);  // player.cpp: a held weapon given RE6's weapon joint (0: none)
void SetStolenWeapon(uintptr_t unit, uintptr_t from, uintptr_t holder);  // player.cpp: a Majini's weapon in player 1's hand
void SetStolenWeaponHand(uint32_t joint);  // player.cpp: the hand holding it (8 / 13; 0 the Majini's own)
void DropStolenWeapon(uintptr_t unit, uintptr_t majini, float floor);  // player.cpp: its fall from player 1's hand
bool JointWorldById(uintptr_t unit, uint8_t id, float (&out)[3]);  // below: a joint's world place by its id
bool HipsWorld(uintptr_t e, float (&out)[3]);                         // below: its hips (the Executioner's past its floor root)
void KnifeWearRe6Move(int player, int which);        // knife_icon.cpp: "Durabilité du couteau", RE6's knife moves (0-2)
void KnifeWearUnits(int player, float units, const char* what);  // knife_icon.cpp: a move's own wear
void StaminaSpendCost(float cost);                   // stamina.cpp: a move's own cost
void SetReverseGrip(uintptr_t unit);                 // player.cpp: a held knife turned to the reverse grip (0: none)
bool EnsureAttachedMatrixHook();                     // player.cpp
uint16_t PlayerHeldItem(uintptr_t player);          // knife.cpp: the item in a player's hand
bool GunFinisherShot(uintptr_t p);                  // gun_finisher.cpp: the gun's own shot (its sounds, a round of its magazine)
bool PairSlotLoaded(uint16_t index);                // re6_motions.cpp: re4_pairs_shared_origin.lmt has that slot
void KnifeWearHit(int player);                       // knife_icon.cpp: a player's knife hit an enemy
uint16_t KnifeSlotItem(int playerIndex);             // inventory.cpp: the sheath's place in use
void ForceNextEnemyMotion(uintptr_t enemy, uint32_t motion);  // below: the next action's first motion
bool RiseFromKnees(uintptr_t e);  // below: a Majini rising from its knees (RE9's axe counter let go)
bool LegStaggered(uintptr_t enemy);              // below: a Majini kneeling from a leg hit (DmgLeg 0x70)
bool BehindMajini(uintptr_t e, uintptr_t p);     // below: player 1 behind it (its Leg Back's side)
bool PlayLegStaggerMove(uintptr_t p, uintptr_t target, bool back);  // swaps.cpp: what its Leg Front / Back prompt plays
int KnifeFinisherMove(uintptr_t p, uintptr_t target, bool back);  // below: RE4 Remake's knife finisher, else -1
bool KnifeForDecap(uintptr_t p, bool finisher);                     // below: a knife in hand or in the sheath for it
bool FinisherKnifeOnly();                                           // below: "Finishers : seulement avec un couteau" on
bool AxeFinisherBack(uintptr_t e, uintptr_t p);                    // below: player 1 behind a rising axe-countered Majini
bool AxeGroundId(const char* id);                                   // below: one of RE9's axe Grounds
bool BodyYaw(uintptr_t e, float& yaw);                              // below: a unit's pelvis's way
bool AxeTwoStageMove(const char* id);                               // below: an RE9 axe kill (the chop, then the pull-out)
bool AxeEscapeKills(uintptr_t holder);                              // below: RE9's axe escape B would kill the holder
bool AxeVariantId(const char* id);                                  // below: an axe move's variant (its group's table row)
bool IsRe9Axe(uint16_t item);                                       // below: one of RE9's axes (under "Haches de RE9...")
bool DecapWithAxe(uintptr_t p, bool finisher);                      // below: the Finisher / Ground's weapon is one of RE9's axes
bool SetEnemyWeaponLeft(uintptr_t majini, uintptr_t weapon);        // player.cpp: a Majini's weapon drawn in its left hand
void ClearEnemyWeaponLeft(uintptr_t majini);                        // player.cpp: back in its own hand
void TickEnemyWeaponsLeft();                                        // player.cpp: forgotten once it no longer holds it
std::atomic<bool> g_axeCounterSheath{ false };       // the axe counter asked by a parry from the sheath's aim: the sheath's axe drawn
bool Re4rDecapMove(const char* id);  // below: RE4 Remake's knife decapitations
bool Re4rReverseGripAt(const char* id, float frame);  // below: the back ones' knife turned over at that frame
bool UseCameraCopyCave(bool on);                    // camera.cpp: its view copy cave (game thread, after the joints are built)
int Re6ParryStateNow();                             // parry.cpp: "État du Majini paré (parade RE6)"
bool PlayNativeMeleeMove(uint8_t action);           // swaps.cpp: the game's melee move on the nearest enemy (free melee)
void Player1BodyDirection(float& forward, float& left);  // movement.cpp
bool Player1InputYaw(float& yaw);                        // movement.cpp: the world yaw of the direction held
bool LowReadyPoseWanted(uintptr_t p);                    // movement.cpp: the handgun's low ready would show
bool CutKnifeRepair(const char* by);                     // below: the knife repair's sharpening cut (false when it does not play)
bool EnsurePromptPressHook();                            // action_log.cpp: the prompts' press and offer hooks
bool Re6GroundLegsToLowReady(uintptr_t p);               // movement.cpp: the leg layer handed to the low ready at once
void Player1MoveDirection(float& forward, float& left);  // below: the side a trainer move plays (a left-handed player mirrored)
void Re6GroundLegs(uintptr_t p, uint32_t motion, bool wholeBody, float startFrame = 0.0f, bool ownRoot = false);  // movement.cpp
bool Re6WeaponTwoHanded(uintptr_t p);                    // re6_motions.cpp
int Re6HeldPoseSlot(uintptr_t p);                        // re6_motions.cpp
void SetRe6CameraDrop(float cm);                         // camera.cpp
void Re6GroundLegsOff(uintptr_t p);
bool Re6GroundLegsMirrored();                       // movement.cpp: the ground's legs play mirrored (a left-handed player)
void Re6AimLayers(uintptr_t p, const uint32_t (&motions)[3], float startFrame, bool sync, float blend = 4.0f);  // movement.cpp
int DualGroundLayers(uintptr_t p, bool slidePose, bool slide, bool level, uint32_t (&layers)[3]);  // dual_pistols.cpp: 0 not dual, 1 a pose, 2 a shot
void LayersMotions(uintptr_t p, uint32_t first, const uint32_t (&motions)[3], float startFrame, float blend);  // movement.cpp
bool StartRe6Layered(int which, float startFrame, bool fromMove);  // below
uint32_t PairVictimMotion(uintptr_t enemy, uint16_t index);  // re6_motions.cpp: an RE4 pair's enemy side in its lists
int Player1MeleeRow();                                       // swaps.cpp: the played character's melee row
void NoteTrainerMeleeKill(uintptr_t enemy);                  // mercenaries.cpp: its time bonus once counted
void PlayEffortGrunt(float gain);                            // parry.cpp: one of the played character's efforts
bool PlayMoveSound(const std::string& bank, int id, float gain);  // parry.cpp: a player bank's request, from its waves
bool ForeignRootAt(int which, uint16_t index, float frame, float (&out)[3]);  // re6_motions.cpp: a motion's root travel
bool MotionRootAt(uint32_t motionEntry, float frame, float (&out)[3]);        // re6_motions.cpp: any motion entry's
bool MotionRootYawAt(uint32_t motionEntry, float frame, float& yaw);         // re6_motions.cpp: a motion's root turn
bool ForeignRootYawAt(int which, uint16_t index, float frame, float& yaw);  // re6_motions.cpp
bool EnvCriticalForced();  // swaps.cpp: "Exécutions contre un mur ou une barrière : coup critique à 100 %" (the played character's)
uint32_t EnemyMotionSlot(uintptr_t enemy, uint32_t entry, const char* what);  // re6_motions.cpp: a motion in its lists
void* JoshActionList();                                                      // swaps.cpp: his pl04action, kept loaded
uint32_t JoshMotionEntry(uint16_t slot);                                     // swaps.cpp: a motion entry of it
bool FlyingParasiteReact(uintptr_t enemy, const char* by);  // knife.cpp: a Kipepeo lets go (Release) or is blown (DmgBlow)
uint32_t SpawnCharacterEffect(int character, int list, uintptr_t unit, int joint);  // parry.cpp: pl<character><list>
void StopGameEffect(uint32_t handle);                                                // parry.cpp
bool LendMovesetForTrainerMove(int set, uint32_t carrier);  // swaps.cpp: a lender's effects, sounds, parts for the move

namespace {
constexpr int kWeskerBank = 0xC, kWeskerPlayerBank = 0xD, kJillBank = 0xE;
// Jill's moves in the second part of her fight (uEm84, Image\Archive\uEm84.arc; user, 2026-10-25: in the free melee and
// the melee swaps as Wesker's), in player 1's free banks 8 / 9 / A (his 0-6 his own, B-E the trainer's, F his events'):
// em84atk (her throw 0x3C, high kick 0x33, round-off 0x0B), em84nml (her cartwheels 0x1E / 0x1F), em84act (her wall
// runs and back flip candidates, for the test action).
constexpr int kJill2ActBank = 0x8, kJill2AtkBank = 0x9, kJill2NmlBank = 0xA;
// Jill's first part (uEm83): her somersault kick AtckKick 0x12 = em83act 0x00 (user, 2026-10-27: "the salto of phase 1
// that opens a dodge prompt, a kick too"). No bank left: em83act goes into bank 8 when one of its moves starts (the
// next em84act move puts its own back: InstallBanks); this pseudo bank says so.
constexpr int kJill1ActBank = 0x18;
// Josh's action list (pl04action, swaps.cpp JoshActionList): his HEAD CRUSH as a pair ("Josh Contre"), put in bank 8
// the same way when it starts; a pair's victim from 0x100 is slot (victim - 0x100) of that list, turned to player 1.
constexpr int kJoshActBank = 0x19;
constexpr int kJoshPairVictim = 0x100;
// RE6's synchronised sides (wesker_moves.cpp's RE6 pairs): kRe6PairVictim + the index of re6_melee.lmt; they start at their own
// origin (hips over it): the enemy is put kRe6PairDistance in front of player 1, facing him.
constexpr int kRe6PairVictim = 0x200;
constexpr float kRe6PairDistance = 100.0f;
// Some pairs placed otherwise (RE6 places each by its attack table): the victim's origin `distance` in front of player 1 and `left`
// to his left (cm). Chris's Leg Back (user, 2026-11-10: "Chris must wrap his arm round the enemy's neck, he is 50 cm off": the hips
// 50-58 cm apart through the hold at 1 m). Piers's Head Flash (user, 2026-11-10: "the character is too far left during the
// animation", "move him a little less than 50 cm to the right", then "too far: bring it back 15 cm", then "perfect sideways, but
// he is a little too far forward, barely 10 cm"): its victim 110 cm in front and 30 cm to his left, player 1 never moved. Leon's Leg Back
// (user, 2026-11-10: "shifted to the left by at least 30 cm"): its victim 30 cm to his left. Helena's Head Flash (user, 2026-11-10:
// "the same, Chris is too far left, at least 40 cm"): its victim 40 cm to his left. Piers's Leg Back (user, 2026-11-10: "the
// opposite, Chris is too far right, 10 cm, maybe a little more"): its victim 12 cm to his right. Jake's Head Flash (user,
// 2026-11-10: "Chris goes a little too far forward, 5 to 10 cm", then at 108 "I see no difference: move the Majini back another ten
// cm"): its victim at 118 cm. Jake's Ground (user, 2026-11-10: "Chris is too far forward too, move the victim 15 cm", then "still too close, another 15 cm", then "maybe I am wrong: back to the start and the other way, 90", then "closer still, 75 maybe", then "better, 5 more and it will be right, 70"): at 70 cm.
struct Re6PairPlace {
    const char* id;
    float distance, left;
};
// The pairs whose victim is thrown far for a fixed time (user, 2026-11-10, Jake's Ground and Sherry's Head Flash: against a wall "it stays
// frozen in the air until the animation ends"; "once it took off, cut the animation and put a backward blow-off in its place, as from a
// shotgun"): at the blow the pair ends and the Majini is blown off by the game's own reaction (walls, landing, dead when it lands at 0).
// Sherry's Head Flash at its blow (user-verified: "perfect"). Jake's Ground (user: "cut too early, and the enemy does not go the right
// way": Jake lifts its J'avo at the blow, frame 100, and lets it go flying at ~114): the blow only damages (a lethal one dies
// when it lands), the pair ends once its root takes off (TickPairLock), the Majini blown off along the throw's way, straight
// (Re6PairTakesOff, its blow-off 0x528: user, "not the spinning fall a shotgun hit gives, really the straight projection").
bool Re6PairBlowsOff(const char* id) { return std::strcmp(id, "melee.free_re6_sherry_head_flash") == 0; }
bool Re6PairTakesOff(const char* id) {
    return std::strcmp(id, "melee.free_re6_jake_ground") == 0 || std::strcmp(id, "melee.free_re6_jake_ground_belly") == 0;
}
// RE6's push over a low barrier into the void (n° 25 / 26): its victim handed to the game's blow-off once over the edge (FallOffLedge).
bool Re6PairFallsOff(const char* id) {
    return std::strcmp(id, "melee.free_re6_common_env_barrier_behind") == 0 || std::strcmp(id, "melee.free_re6_common_env_barrier_facing") == 0;
}
constexpr Re6PairPlace kRe6PairPlaces[] = {
    { "melee.free_re6_chris_leg_back", 55.0f, 0.0f },
    { "melee.free_re6_piers_head_flash", 110.0f, 30.0f },
    { "melee.free_re6_leon_leg_back", kRe6PairDistance, 30.0f },
    { "melee.free_re6_helena_head_flash", kRe6PairDistance, 40.0f },
    { "melee.free_re6_piers_leg_back", kRe6PairDistance, -12.0f },
    { "melee.free_re6_jake_head_flash", 118.0f, 0.0f },
    { "melee.free_re6_jake_ground", 70.0f, 0.0f },
    // Ada's Head Flash (user, 2026-11-10: "Chris slightly too far right (5 cm)", then at 5 "no difference: still too far right of the
    // Majini's shoulders in the scissors", then at 15 "the gap looks even larger, you move it the wrong way: back to 0 and 5 cm the other
    // way"): its victim 5 cm to his left (Ada's scissors read the other way round from Piers's Leg Back), then "better, the right way, not
    // enough: 10": 10 cm to his left.
    { "melee.free_re6_ada_head_flash", kRe6PairDistance, 10.0f },
    // Its face-down one (user, 2026-11-10: "Chris is shifted about 20 cm to the left"): its victim 20 cm to his left.
    // Ada's Leg Back (user, 2026-11-10: "Chris a little too far forward: back 5 cm for now", then "better, another 5, and Chris is 5 cm to
    // the left"): its victim at 110 cm, 5 cm to his left (from behind, as Piers's Leg Back).
    { "melee.free_re6_ada_leg_back", 110.0f, 5.0f },
    { "melee.free_re6_common_knife_counter", kRe6PairDistance, -60.0f },  // user, 2026-11-10: "Chris about 60 cm to the right"
    { "melee.free_re6_jake_ground_belly", 70.0f, 20.0f },  // turned the other way (fromBehind), the face-up one's distance to start
    // The knife's throat cut (user, 2026-11-10: "Chris too far behind the Majini: at least 15 cm closer", then "another 10 cm").
    { "melee.free_re6_common_throat_cut", 75.0f, 0.0f },
    // The machete disarm (user, 2026-11-10: "Chris too far from the Majini: at least 20 cm closer", then "another 20 cm").
    { "melee.free_re6_common_machete_counter", 10.0f, 0.0f },  // then "still 20 cm closer" (40), again (20), "10 cm more" (10)
    // The gun counter, bottles included (user, 2026-11-10: "the bottle counter works but I am much too far: bring Chris 45 cm closer").
    { "melee.free_re6_common_gun_counter", kRe6PairDistance - 55.0f, 0.0f },  // then "still 10 cm closer" (45)
    // The armed-zombie counters and the weapon steal: RE6 plays both sides from the same origin (recorded 2026-11-10: the player and the
    // zombie at the same place from the pair's first frame).
    { "melee.free_re6_common_club_counter_1", 0.0f, 0.0f },
    { "melee.free_re6_common_club_counter_2", 0.0f, 0.0f },
    { "melee.free_re6_common_weapon_steal", 0.0f, 0.0f },
    // The environmental executions (recorded in RE6 2026-11-11, research/re6_live/env_origin.py): RE6 puts both units at the same place on
    // the pair's frames ~23-47, each moved by its root; the J'avo's side's origin from the player's, the roots before the import's reroot.
    { "melee.free_re6_common_env_wall", 54.9f, -40.9f },         // AcA 3E / CoC 3E (the user's "wall at the side")
    { "melee.free_re6_common_env_table_side", 88.7f, -45.3f },   // AcA 42 / CoC 42 ("barrier at the side")
    { "melee.free_re6_common_env_table_front", 64.0f, -50.4f },  // AcA 44 / CoC 44 (a table / barrier, from the front)
    // From a height (the J'avo's origin 100 cm up from below, on the floor from above: research/re6_live/env_origin.py).
    { "melee.free_re6_common_env_below_facing", 112.8f, -28.2f },  // AcA 36 / CoC 36 ("from below, the enemy facing me")
    { "melee.free_re6_common_env_below_behind", 92.2f, -40.9f },   // AcA 38 / CoC 38 ("from below, the enemy's back")
    { "melee.free_re6_common_env_above_facing", 119.3f, -43.0f },  // AcA 3A / CoC 3A ("from above")
    { "melee.free_re6_common_env_above_behind", 114.0f, -45.8f },  // AcA 3C / CoC 3C (from above, its back: not recorded)
    // The kick into the void (n° 40, no pair): the enemy 80 cm ahead of player 1 when it starts (its foot meets it at frame 18, 23 cm on).
    { "melee.free_re6_common_ledge_kick", 80.0f, 0.0f },
    // The push over a barrier into the void (not recorded live: research/re6_live/env_push_off.py, the offset holding over frames 12-26 /
    // 26-40, spread 0.1).
    { "melee.free_re6_common_env_barrier_behind", 109.9f, -41.0f },  // AcA 4A / CoC 4A (its back to the player)
    { "melee.free_re6_common_env_barrier_facing", 101.8f, -41.3f },  // AcA 4C / CoC 4C (facing him)
};
// The characters' duo moves of Mercenaries Reunion (user, 2026-11-05: the actions 0x47 / 0x48 asked of Chris played his
// TAG UPPER and TAG NECK - "add them to the free melee, and every character's"): the melee table's moves 0x19 / 0x1A
// (TAG ...) give their slot in the character's action list. Each list loaded once and kept, put in bank 8 when its move
// starts (as Josh's): Chris's and Sheva's long lists (the loose copies of tools/extract_reunion_motions.py; their short
// ones lack these slots), the Reunion characters' own.
struct PlayerMoveList {
    const char* archive;  // nullptr: a loose file of nativePC_MT
    const char* path;
    int loanSet;  // its character in swaps.cpp kLoanSets: its effects, sounds and model parts lent for the move
};
constexpr PlayerMoveList kPlayerLists[] = {
    { nullptr, "pawn\\pl\\pl00\\motion\\pl00action_reunion", 7 },       // 0 Chris
    { nullptr, "pawn\\pl\\pl01\\motion\\pl01action_reunion", 0 },       // 1 Sheva
    { "uPl04JoshCos2", "pawn\\pl\\pl00\\motion\\pl04action", 3 },       // 2 Josh
    { "uPl05ExcellaNormal", "pawn\\pl\\pl01\\motion\\pl05action", 6 },  // 3 Excella
    { "uPl06BarryNormal", "pawn\\pl\\pl00\\motion\\pl06action", 4 },    // 4 Barry
    { "uPl07RebeccaNormal", "pawn\\pl\\pl01\\motion\\pl07action", 5 },  // 5 Rebecca
    { "uPl03WeskerCos1", "pawn\\pl\\pl00\\motion\\pl03action", 2 },     // 6 Wesker (bank kWeskerListBank: 0x2E is the handgun's)
};
constexpr int kPlayerListBank = 0x28;  // + the index in kPlayerLists
constexpr int kChrisListBank = kPlayerListBank, kShevaListBank = kPlayerListBank + 1, kJoshListBank = kPlayerListBank + 2,
              kExcellaListBank = kPlayerListBank + 3, kBarryListBank = kPlayerListBank + 4,
              kRebeccaListBank = kPlayerListBank + 5;
constexpr int kWeskerListBank = 0x31;  // kPlayerLists[6] (user, 2026-12-01: his PALM HOOK in Chris's head mix)
void* g_playerLists[std::size(kPlayerLists)] = {};
// The handgun's weapon list (pl00wp02 / pl01wp02 by the played character's sex), its reload 0x20 played with the knife in hand: "Réparer le
// couteau en main (recharger)"'s animation (user, 2026-11-12: "play a reload animation with the knife in hand; RE9's repair later").
constexpr int kHandgunListBank = 0x2E;
void* g_handgunLists[2] = {};
// A bank of kPlayerLists: its index (-1 none).
int PlayerListIndex(int bank) {
    if (bank == kWeskerListBank) return 6;
    return bank >= kPlayerListBank && bank < kPlayerListBank + 6 ? bank - kPlayerListBank : -1;
}
static_assert(std::size(kPlayerLists) == 7);
bool PlayerListBank(int bank) { return PlayerListIndex(bank) >= 0; }
// Leon's moves (user, 2026-10-28: in the free melee and the dodges, tested on Chris one by one): pseudo banks for the
// lists of DataDir\motions re6_motions.cpp puts in empty slots of player 1's own lists (ForeignMotion): RE4 (2005)
// re4_leon_moves.lmt (tools/re4_build_moves.py, research\re4_anims\REPORT.md), RE4 Remake re4r_leon_parry.lmt and
// re4r_leon_grab_moves.lmt (tools/re4r_to_lmt.py, research\re4r_anims).
constexpr int kRe4LeonBank = 0x20, kRe4rParryBank = 0x21, kRe4rGrabBank = 0x22, kRe6EvadeBank = 0x23;
// The RE6 melee test bank (user, 2026-11-09, research: re6_melee.lmt put whole in bank 8 as Josh's list): its motion is
// g_re6TestIndex ("Test : corps à corps de RE6 (AcA)").
constexpr int kRe6MeleeBank = 0x24;
constexpr int kRe3DodgeBank = 0x25;  // RE3 remake's dodges: re6_motions.cpp's fifth list (re3r_jill_dodges.lmt)
constexpr int kRe4rCrouchBank = 0x26;  // RE4 remake's crouch: re6_motions.cpp's re4r_crouch.lmt (Re4rCrouchMotion)
constexpr int kTacticalBank = 0x27;    // re6_motions.cpp's tactical_reloads.lmt (TacticalReloadMotion): 2 the knife repair's sharpening
constexpr int kClimbBank = 0x2F;       // re6_motions.cpp's re4r_ndesu_climb.lmt (ClimbMotion): the climb on the kneeling Ndesu
// re6_motions.cpp's re9_leon_moves.lmt (Re9Motion): RE9's kicks 0-16, RE4 remake's 17-24, RE9's handgun motions 25-65; index 0xFFFF = the
// test's choice g_re9TestIndex (the "Test : ..." sliders of Leon's animations).
constexpr int kRe9Bank = 0x30;
std::atomic<int> g_re9TestIndex{ 0 };
std::atomic<int> g_re6TestIndex{ 0 };
void* g_jill1ActList = nullptr;  // pawn\em\em83\motion\em83act, reference kept
constexpr uint32_t kCarrier = 0x81;  // pl_act_emotion

struct ListSource {
    const char* archive;
    const char* path;
    int bank;
};
constexpr ListSource kLists[] = {
    { "uEm80", "pawn\\em\\em80\\motion\\em80", kWeskerBank },
    { "uEm80", "pawn\\em\\em80\\motion\\em80_pl", kWeskerPlayerBank },
    { "uEm83", "pawn\\em\\em83\\motion\\em83evt", kJillBank },
    // Optional: without them only Jill's second-part moves fail.
    { "uEm84", "pawn\\em\\em84\\motion\\em84act", kJill2ActBank },
    { "uEm84", "pawn\\em\\em84\\motion\\em84atk", kJill2AtkBank },
    { "uEm84", "pawn\\em\\em84\\motion\\em84nml", kJill2NmlBank },
};
constexpr size_t kRequiredLists = 3;

struct Move {
    const char* name;
    int bank;
    uint16_t index;
};
constexpr Move kMoves[] = {
    { "garde (em80 0x74)", kWeskerBank, 0x74 },
    { "contre (em80_pl 0x01)", kWeskerPlayerBank, 0x01 },
    { "esquive DmgNot 0x71 (em80 0x14)", kWeskerBank, 0x14 },
    { "esquive DmgNot 0x72 (em80 0x13)", kWeskerBank, 0x13 },
    { "esquive DmgNot 0x75 (em80 0x18)", kWeskerBank, 0x18 },
    { "esquive DmgNot 0x76 (em80 0x19)", kWeskerBank, 0x19 },
    { "esquive DmgNot 0x77 (em80 0x26)", kWeskerBank, 0x26 },
    { "esquive DmgNot 0x79 (em80 0x17)", kWeskerBank, 0x17 },
    { "projection de Jill (em83evt 0x01)", kJillBank, 0x01 },
    { "coup de pied AtkKick 0x24 (em80 0xC8)", kWeskerBank, 0xC8 },
    { "coup de pied AtkKick 0x25 (em80 0xC9)", kWeskerBank, 0xC9 },
    { "coup de pied AtkKick 0x26 (em80 0xCA)", kWeskerBank, 0xCA },
    { "balayage AtkLowKick 0x56 (em80 0xDE)", kWeskerBank, 0xDE },
    { "riposte de fin d'esquives EscapeTurn 0x6F / 0x70 (em80 0x2C)", kWeskerBank, 0x2C },
    // Jill, second part (MODLOG): her wall runs (one motion each: up 0x00 -> 0x01 -> 0x04, off with a somersault 0x03 /
    // 0x07) and the back flip candidates (seen once by the user, not logged).
    { "Jill 2 : course murale, début (em84act 0x00)", kJill2ActBank, 0x00 },
    { "Jill 2 : course murale, montée (em84act 0x01)", kJill2ActBank, 0x01 },
    { "Jill 2 : course murale, arrivée (em84act 0x04)", kJill2ActBank, 0x04 },
    { "Jill 2 : course murale, salto (em84act 0x03)", kJill2ActBank, 0x03 },
    { "Jill 2 : course murale, salto (em84act 0x07)", kJill2ActBank, 0x07 },
    { "Jill 2 : flip arrière ? (em84nml 0x20)", kJill2NmlBank, 0x20 },
    { "Jill 2 : flip arrière ? (em84nml 0x21)", kJill2NmlBank, 0x21 },
    { "Jill 2 : flip arrière ? (em84act 0x1E)", kJill2ActBank, 0x1E },
    { "Jill 2 : flip arrière ? (em84act 0x1F)", kJill2ActBank, 0x1F },
    // Her round-off somersault (user: em84atk 0x0B, first taken for it, is her drawing both pistols): the candidates.
    { "Jill 2 : rondade ? (em84atk 0x03)", kJill2AtkBank, 0x03 },
    { "Jill 2 : rondade ? (em84atk 0x06)", kJill2AtkBank, 0x06 },
    { "Jill 2 : rondade ? (em84atk 0x0C)", kJill2AtkBank, 0x0C },
    { "Jill 2 : rondade ? (em84atk 0x0E)", kJill2AtkBank, 0x0E },
    { "Jill 2 : rondade ? (em84atk 0x0F)", kJill2AtkBank, 0x0F },
    // Her forward sweep (AtckAshibarai / AtckAshibaraiHit, seen once by the user, never logged): the candidates, 0x34 / 0x35
    // beside her kick first.
    { "Jill 2 : balayage ? (em84atk 0x34)", kJill2AtkBank, 0x34 },
    { "Jill 2 : balayage ? (em84atk 0x35)", kJill2AtkBank, 0x35 },
    { "Jill 2 : balayage ? (em84atk 0x0A)", kJill2AtkBank, 0x0A },
    { "Jill 2 : balayage ? (em84atk 0x05)", kJill2AtkBank, 0x05 },
    { "Jill 2 : balayage ? (em84atk 0x3D)", kJill2AtkBank, 0x3D },
};
// (em80 0x28 and the sidestep 0x07 were dropped: a step and a half turn, neither dodge nor attack - user.)

void* g_lists[std::size(kLists)] = {};  // references kept
std::atomic<uint32_t> g_pendingMotion{ 0 };  // (bank << 8) | index for player 1's next layer 0 motion
std::atomic<DWORD> g_pendingSince{ 0 };
std::atomic<float> g_pendingBegin{ 0.0f };   // its start frame (CombatMove::begin)
float g_beginNow = -1.0f;                    // game thread: the start frame of the motion just put (MoveBeginStart)
// The carrier action 0x81 is the game's speech gesture: a borrowed boss move made Chris call the partner, who answered
// (user, 2026-10-27). The players' voice lines are skipped from a move's start for 2.5 s (player.cpp's voice hook).
std::atomic<DWORD> g_bossMoveStart{ 0 };
std::atomic<uintptr_t> g_thrownUnit{ 0 };    // a Majini in Jill's throw: its BackHoldDmg motion becomes Jill's
std::atomic<DWORD> g_thrownSince{ 0 };
// The riposte's motion: the guard em80 0x74 (bank C), or Chris's counter on Wesker em80_pl 0x01 (bank D) for the
// RE6-style parry (user, 2026-10-23); both invulnerable, the guard alone sped up.
std::atomic<uint32_t> g_riposteMotion{ 0 };
// The counter's target: its cObjAdj contacts with player 1 dropped while the counter plays (user, 2026-10-23: Chris and
// the Majini were both pushed at the parry, as with Jill's throw before).
std::atomic<uintptr_t> g_counterTarget{ 0 };
// The counter's punch still to land on g_counterTarget (parry.cpp CounterPunchLands at its kCounters frame).
std::atomic<bool> g_counterPunchDue{ false };
// An enemy's next layer 0 motion replaced (parry.cpp: the RE6 parry's arm hit 0x514), within 500 ms of the request.
std::atomic<uintptr_t> g_forcedMotionUnit{ 0 };
std::atomic<uint32_t> g_forcedMotion{ 0 };
std::atomic<DWORD> g_forcedMotionTick{ 0 };
// Its start frame and blend (ForceNextEnemyMotionFrom; GroundRollStart applies them in the same SetMotion call): 0 = the game's.
std::atomic<float> g_forcedMotionStart{ 0.0f };
std::atomic<float> g_forcedMotionBlend{ 0.0f };
std::atomic<uintptr_t> g_forcedStartUnit{ 0 };
// The straight blow-off (Re6PairTakesOff, Re6PairBlowsOff; user, 2026-11-10: "not the spinning fall", "always the right one, not random"):
// that Majini's DmgFlyoff flights (the game picks one of 0x528 / 0x52A / 0x52C for a front hit) become 0x52A and their landings 0x52B,
// for 3 s. Measured frame by frame on bone 1 (the game plays the flight 0.3-0.4 s, until it lands): 0x528 turns 317 degrees round the
// vertical in its first 25 frames (the spin), 0x52A goes straight back to horizontal (106 degrees, no turn), 0x52C straight back into
// a back flip (141), 0x534 only tilts back 75 (user: "less pretty").
std::atomic<uintptr_t> g_straightBlowUnit{ 0 };
std::atomic<DWORD> g_straightBlowTick{ 0 };
float g_thrownSpeed = 0.0f;    // render thread: its own motion speed (1.2 in Mercenaries), back after the throw
bool g_thrownLethal = false;   // render thread: the throw's damage kills it once it lies
// A survivor of Jill's second throw, up again with Chris's side of it: its getup request 0x6B becomes its Wait.
std::atomic<uintptr_t> g_jill2Survivor{ 0 };
// Out of a knife escape standing (user, 2026-11-16: "as soon as it is pushed off, the dog jumps on Chris again at once", then "no need to
// forbid its attacks: natively it waits once one gets free; just force none for 2.5 s"): for kEscapeCooldownMs no forced attack, rush
// or shortened wait on it (licker.cpp, enemies.cpp: EscapeCooldown); its AI's own attacks free.
std::atomic<uintptr_t> g_escapeCooldownUnit{ 0 };
std::atomic<DWORD> g_escapeCooldownSince{ 0 };
constexpr DWORD kEscapeCooldownMs = 2500;
std::atomic<DWORD> g_jill2SurvivorSince{ 0 };
// Jill's Caught motion 0x23 is in her bank 0 list em83dmg (146 frames; her bank 5 is em83evt, whose 0x23 is a held
// motion of 104 frames - user: the Majini started a hold and froze). Given to the Majini in its free bank E.
constexpr uint32_t kJillThrownMotion = 0xE23;
void* g_jillDamageList = nullptr;  // pawn\em\em83\motion\em83dmg, reference kept
// Jill's second throw (her Catch em84atk 0x3C on player 1): the Majini plays Chris's side of it, em84evt 0x00 (247
// frames: his motion 0xF00 when she throws him, motions.log 2026-10-25), in its free bank C. The thrown motion of the
// throw in progress: one or the other.
constexpr int kJill2VictimBank = 0xC;
constexpr uint32_t kJill2VictimMotion = static_cast<uint32_t>(kJill2VictimBank) << 8;
std::atomic<uint32_t> g_thrownMotion{ kJillThrownMotion };
std::atomic<uint32_t> g_pairMotion{ 0 };  // the last RE4 pair side played by a Majini (its motion id in its lists)
std::atomic<int> g_pairMotionVictim{ -1 };  // its side (CombatMove::victim): RE4 pairs below kRe6PairVictim
// RE4 pairs' sides (scratchpad lying_poses.py on re4_pairs_shared_origin.lmt and em10_g05, 2026-10-31): the suplexed one
// ends on its back, the neck-broken one on its belly, each with its head the other way round than the game's lying
// motions want (those start with the hips on the unit's origin, the head opposite its facing on the back - em10_g05
// 0x52 / 0x54 / 0x56 / 0x3C - and along it on the belly - 0x53 / 0x55 / 0x57 / 0x3D, 6 degrees off) and its body away
// from its origin: the unit is turned and moved under the body when its next motion is one of those (PairLyingRealign).
bool PairEndsFaceDown(int victim) {
    return victim == 2 || victim == 16 || (victim >= 70 && victim <= 84) ||  // RE4 Remake's knife decapitations 70-84 (knife_contact.py)
           victim == 190 || victim == 192;  // Wesker's falls at the RE5 combos' end (tools/re5_wesker_combo_pairs.py)
}  // RE4 Remake's suplex ends on its belly too (its spine's front down)
std::atomic<uintptr_t> g_pairVictim{ 0 };  // the unit playing a pair's side, until it lies in one of the game's motions
std::atomic<DWORD> g_pairVictimTick{ 0 };
std::atomic<bool> g_pairPuppet{ false };   // the puppet in a pair: from its pair's side straight to its getup
// Killed during the pair (user, 2026-10-31: "Chris's neck break kills at the twist, then the dead enemy falls"): its death
// action's first motion is the pair's side going on from where it was (PairCorpseMotion).
std::atomic<uintptr_t> g_pairCorpse{ 0 };
std::atomic<DWORD> g_pairCorpseTick{ 0 };
std::atomic<float> g_pairCorpseFrame{ 0.0f };
// Its own death motion asked once the pair's fall is over (TickThrown): realigned under the body (PairLyingRealign).
std::atomic<uintptr_t> g_corpseRealign{ 0 };
std::atomic<bool> g_corpseFaceDown{ false };
std::atomic<int> g_pairCorpseVictim{ -1 };  // the killed pair's victim side (KillPairVictim)
// A pair whose victim ends standing (Leon's RE4 Remake knife escape, re4_pairs_shared_origin.lmt 14: the Ganado stands all along, hips 93-108 cm
// up): its Majini while its side plays (TickThrown ends it standing).
std::atomic<uintptr_t> g_standingPair{ 0 };
// 22: Mendez's side of Leon's knife escape from him, on the Executioner / the axe man (tools/re4r_mendez_pair.py).
// 24: the licker's side of Leon's dog escape (tools/re4r_licker_pair.py: the dog lands on its feet).
// 33-43 odd: RE9's wall kicks' "_down" sides (the zombie stunned standing against the wall; killed: their "_die" side, KillPairVictim).
bool StandingEndPair(int victim) {
    return victim == 14 || victim == 20 || victim == 22 || victim == 24 || victim == 26 || (victim >= 33 && victim <= 43 && victim % 2) ||
           victim == 136 || victim == 138 || victim == 140 ||  // RE9's axe counters: held on its knees (TickThrown)
           victim == 142;  // RE9's axe escape A: pushed away, standing (B knocks it down on its back: its own getup)
}  // 20: Leon's RE4 Remake back escape B (the Ganado stays up)
// A native death started part-way (the machete disarm's victim: its standing death from its knees): the unit, its first motion's frame.
std::atomic<uintptr_t> g_corpseNative{ 0 };
std::atomic<float> g_corpseNativeStart{ 0.0f };
std::atomic<uint32_t> g_corpseNativeMotion{ 0 };  // its first motion instead of the death's own (0: the death's)
// Test sliders of the pairs' placement (0 the neck break, 1 the suplex: Chris's side / forward offset in cm, his turn
// in degrees), removed once set (user).
std::atomic<float> g_pairTest[2][3]{};
void PairTestOffset(int test, float& side, float& forward, float& turn) {
    side = g_pairTest[test][0].load();
    forward = g_pairTest[test][1].load();
    turn = g_pairTest[test][2].load();
}
void* g_jill2EventList = nullptr;  // pawn\em\em84\motion\em84evt, reference kept
// Jill's second throw on Jill herself (user, 2026-10-25: Chris played her throw and she the game's own Caught, out of
// step, not Chris's side of it): she plays Chris's side (em84evt 0x00, the list given in her bank C) from his origin,
// turned to him, through her knock down with its motion replaced, collision off and held there while his motion plays;
// the throw's damage without her reaction (Strike), never her last health point.
std::atomic<uintptr_t> g_jillVictim{ 0 };
// The leap's target (the nearest enemy within 3 m at its start: caught from 20 % of the leap, as the native one at frame
// 36, user: "hard to touch Jill on the move"). Neither is held after the start: in the native catch both move with their
// motions (sampled: together 70 cm forward from frame 35, then Chris 2.8 m behind her from frame 50: thrown over her);
// held on the spot the victim never went over (user).
uintptr_t g_leapTarget = 0;
// Jill knocked down by a move of the trainer's (user, 2026-10-25: after the new moves she "teleports standing"): her AI's
// next request out of that fall becomes her getup (DmgGetup), as after a fall of the game's own.
std::atomic<uintptr_t> g_jillKnocked{ 0 };
std::atomic<DWORD> g_jillKnockedTick{ 0 };
float g_jillVictimAt[3] = {}, g_jillVictimQuat[4] = {};
DWORD g_jillVictimSince = 0;
bool g_jillVictimSeen = false;
// Jill's throw on an Executioner (uEm20: no back hold nor lying state of its own, user 2026-10-22): its Dmg action
// (cEm20ActDmg, init RVA 0x474880 plays its layer 0 motion, update RVA 0x46A2E0 ends it with that motion: +0x388 & 4)
// carries Jill's motions in turn, thrown em83dmg 0x23 -> lying 0x25 (180 frames, her own after Caught) -> a Majini's
// face-up getup (em10_g05 0x54 of RiseFaceUp, in its bank D; user: Jill's own getup 0x06 looked like playable Jill and
// took the camera onto him), each phase a new Dmg request put in place of
// what its AI asks once the phase's motion ended (WeskerPuppetRequest, enemy request hook); a lethal throw dies lying
// (Die 0x23 with the lying motion). Phase 1..3, 4 = its death asked (lying motion pending), 0 = none.
std::atomic<uintptr_t> g_puppet{ 0 };
std::atomic<int> g_puppetPhase{ 0 };
std::atomic<uint32_t> g_puppetMotion{ 0 };  // the puppet's next layer 0 motion (SetMotion hook)
std::atomic<DWORD> g_puppetSince{ 0 };      // its phase's start
std::atomic<bool> g_puppetOwn{ false };     // our own request is going through the request hook
constexpr int kMajiniRiseBank = 0xD;
uint32_t kPuppetMotions[3] = { 0xE23, 0xE25, 0xD54 };  // the getup falls back on Jill's 0xE06 without the Majini's list
void* g_majiniRiseList = nullptr;  // pawn\em\em10\motion\em10_g05, reference kept
// "Relevé acrobatique" (user): player 1 gets up from a knock down with Jill's getups (em83dmg 0x06 from the back,
// 0x07 from the belly; her DmgGetup init RVA 0x5363D0 picks one of them) in his free bank B: his getup actions
// pl_act_damage_get_up_front 0x97 (lying on his back: his own motion pl00damage 0x06, logged) / _back 0x98 (their
// motions come from the action tables, not their inits; user: the first try had them swapped).
constexpr int kPlayerJillDamageBank = 0xB;
std::atomic<bool> g_acrobaticGetup{ false };
// "Roulade arrière au sol (RE6)" (user, 2026-10-26: "as in RE6, Chris knocked down with the run button held plays it to
// cut the wait on the ground before getting up"): Chris's back roll of Lost in Nightmares, his dodge of the DLC Wesker's
// stomp (Humituke_Kaihi_PL, init RVA 0x520020: bank F + its character's base [+0x28] + 0x20; pawn\em\ema2\motion\ema2_pl
// 0x20, 81 frames, from lying on his back to a guard, about 1.9 m; uEma2.arc). The first one taken, 0x1E (127 frames),
// is the struggle's escape Humituke_Esc_PL (init RVA 0x51FFA0: + 0x1E; user: "not that one").
// in player 1's free bank 7. Lying on his back (lie_wait front 0x95) with the run button held, his getup front 0x97 is
// asked at once and plays it (SetMotion hook), in place of pl00damage 0x06 (or Jill's with "Relevé acrobatique").
constexpr int kPlayerRollBank = 0x7;
constexpr uint32_t kGroundRollMotion = (static_cast<uint32_t>(kPlayerRollBank) << 8) | 0x20;
std::atomic<bool> g_groundRoll{ false };
std::atomic<DWORD> g_groundRollAsked{ 0 };  // our getup asked then
// What the run button's getup plays (user, 2026-11-19: "a choice between the roll, the native getup - still cutting the wait - and Leon's
// getups (the acrobatic ones from the back and from the belly)"): 0 the rolls, 1 the game's own getups, 2 the acrobatic getups.
std::atomic<int> g_groundGetupStyle{ 0 };
// Thrown down he never lies waiting (0x95): blow_s 0x86 (pl00damage 0x04 / 0x05 / 0x16 / 0x17), blow_l 0x89 (0x0C /
// 0x0D), knock_down 0x8B / 0x8C (0x13) play the fall and the wait on the ground in one motion, then the game asks 0x97
// (user, 2026-10-26: "it starts after the wait, useless"). Landed = his hips (joint 0, world matrix [P+0x318] + 0x50,
// translation +0x80) under 35 cm above his feet (P+0x34), facing up = joint 1's z axis (+0x70) pointing up (y > 0.6).
// Every way he is thrown down (user: "he has several, all of them"): blow_s 0x86-0x88, blow_l 0x89 / 0x8A, knock_down
// 0x8B / 0x8C, damage_wesker_blow 0xAF / _wall_hit 0xB0; the landing read from his skeleton, not per motion.
// Face down (user, 2026-10-26: "a forward roll then"; no game has one from the belly: RE5's lists and the DLC's only
// get up plainly - pl00damage 0x07 - and RE6's damage list pl0000DmA has no upper body): his dodge roll forward
// (roll_front 0x51, pl00action 0x22 = motion 0x122, 82 frames: bent forward to 16, hands down at 20, on his back
// curled 24-32, standing by 56) from its frame 20, so he pushes off the ground into it.
constexpr uint32_t kForwardRollAction = 0x51, kForwardRollMotion = 0x122;
constexpr float kForwardRollStart = 20.0f;
std::atomic<DWORD> g_bellyRollAsked{ 0 };

bool FallAction(uint32_t action) { return (action >= 0x86 && action <= 0x8C) || action == 0xAF || action == 0xB0; }

bool LyingFaceDown(uintptr_t p);  // below

// Its hips (joint 0) and the next joint's front (a Majini's pelvis, id 15; a player's spine, id 1). The Executioner's skeleton starts with
// a root on the floor (index 0, id 0) before its hips (index 1, id 0 again) and pelvis (index 2, id 15) - read live, 2026-11-10: its hips
// were read at 0 cm, never lying, and it got up with the getup from the back after falling on its belly (user): one joint further there.
bool LyingOnBack(uintptr_t p, float* hipHeight, float* facing) {
    uintptr_t joints = 0;
    float hip[3]{}, z[3]{}, feet = 0;
    uint8_t second = 0xFF;
    if (!mem::Read(p + 0x318, joints) || !joints) return false;
    const uintptr_t first = joints + (mem::Read(joints + 0x90 + 7, second) && second == 0 ? 0x90 : 0);
    if (!mem::SafeRead(reinterpret_cast<void*>(first + 0x80), hip, sizeof(hip)) ||
        !mem::SafeRead(reinterpret_cast<void*>(first + 0x90 + 0x70), z, sizeof(z)) || !mem::Read(p + 0x34, feet))
        return false;
    *hipHeight = hip[1] - feet;
    *facing = z[1];
    return *hipHeight < 35.0f && *facing > 0.6f;
}

bool DownFaceDown(uintptr_t e);  // below
bool LyingFaceDown(uintptr_t p) {
    float hip = 0, facing = 0;
    LyingOnBack(p, &hip, &facing);
    return hip > 0.0f && hip < 35.0f && facing < -0.6f;
}
// Not by its state (user, 2026-11-10: "it turned the enemy over though it was already on its back": a Majini on its back is in the
// face-down states too - RiseFaceDown 0x6B, the AI's pick after a fall, MODLOG session 15): its pelvis alone.
bool DownFaceDown(uintptr_t e) {
    uint32_t action = 0;
    mem::Read(e + 0x10E0, action);
    float hip = 0, facing = 0;
    LyingOnBack(e, &hip, &facing);
    LOG("wesker moves: %08X down (action %X): hips %.0f cm, pelvis front %.2f", static_cast<unsigned>(e), action, hip, facing);
    return hip > 0.0f && hip < 45.0f && facing < 0.0f;
}
void* g_ema2PlayerList = nullptr;
// The classes thrown that way: their Dmg slots (two of them, not the same twice in a row), their death played lying and
// the deaths their AI may ask. The chainsaw Majini (uEm22, user 2026-10-23) has the Executioner's layout (its action
// table read live): cEm22ActDmg 0x17 / 0x18 / 0x1D / 0x1E (init RVA 0x47BBD0 plays motion 0x50 / 0x51 through VA
// 0x9D9EC0, 0x1D / 0x1E also turn it; update RVA 0x478460 ends it with the motion, +0x1BA0 = 1, as cEm20ActDmg), Die
// 0x1F, DieLie 0x20, DieBomb 0x21, DieIce 0x22, Getup 0x23; its banks 1-F are free.
struct PuppetClass {
    uintptr_t vtable;  // RVA
    int dmg[3];
    int die, deathFirst, deathLast;
    const char* name;
    uint32_t ownGetup;    // its own getup motion (bank 0), else a Majini's (a human)
    bool driven = false;  // its phases follow the motions' frames (TickDrivenPuppet), its AI refused meanwhile
    // Out of a synchronised kill (WeskerForcedGetup: lying on his belly): his getup from the belly (bank 0), then this
    // action of his in place of his AI's (-1: his AI).
    uint32_t fallenGetup = 0;
    int afterFallen = -1;
};
// The Reaper (uEm34, user 2026-10-23: "try it anyway", then "very good"): its Damage is a multi-step state machine, but
// cEm34ActMotion 0x05 / 0x07 plays one motion (init RVA 0x4A5930: motion 0x0C / 0x0E through vfunc +0x168) and ends with
// it (update RVA 0x4A08B0, +0x1BA0 = 1), as cEm20ActDmg. Blown 0x21 / Die 0x22. Its getup: without one it stood up at
// once and killed him (user); cEm34ActBlown (init RVA 0x4A61E0 plays 0x5C, update RVA 0x4A0FF0 then 0x5B once it lands)
// gets up with motion 0x5B.
// Wesker (uEm80, user 2026-10-25: "Jill's throw does not work on him"): cEm80ActDmgS 0x58-0x63 (init RVA 0x51A430 plays
// one layer 0 motion chosen by its slot, update RVA 0x511660 ends with it: +0x388 & 4 / 5 or its last frame, then
// +0x1BA0 = 1; in the fight's room 0x2C2 the end waits for RVA 0x508370 too: layer 0's motion ended). His action table
// read live (MODLOG). No death in this fight: the throw never takes his last health point (Strike); his motion banks 4-F
// are free. Driven (user: "he stays on the ground for three hours"): Jill's lying motion never ends there and his AI
// asks nothing meanwhile, and his thrown motion was cut at 1.2 s by an early end flag; so thrown em83dmg 0x23 to its last
// frame (he lands about 1 s before it), then at once his own getup after the native counter (user: em80 0x2D, 122
// frames; his NeeNg 0x34 plays 0x23, 144 frames, then 0x2D), then his AI again.
constexpr PuppetClass kPuppetClasses[] = {
    { 0xB748A8, { 0x1D, 0x1E, 0x1D }, 0x23, 0x23, 0x25, "Executioner", 0 },  // uEm20: cEm20ActDmg, cEm20ActDie
    // Lost in Nightmares' axe man (uEm27, user 2026-10-26: "Jill's throw does not throw the DLC's monster"): the
    // Executioner's actions under their cEm20 names in the same slots (table read live: AtkCatch 0x17, KneelDown 0x1C,
    // Dmg 0x1D-0x1F, Die 0x23, DieBomb 0x24, DieIce 0x25, AtkExecCatch 0x30 / Kill 0x31).
    { 0xB74E38, { 0x1D, 0x1E, 0x1D }, 0x23, 0x23, 0x25, "Lost in Nightmares' Executioner", 0 },
    { 0xB75B20, { 0x17, 0x18, 0x17 }, 0x1F, 0x1F, 0x22, "chainsaw", 0 },     // uEm22
    { 0xB7AA88, { 0x05, 0x07, 0x05 }, 0x22, 0x21, 0x22, "Reaper", 0x5B },    // uEm34: cEm34ActMotion
    // A neck break leaves him on his belly (user, 2026-10-26: "not the getup after the counter, his back; the one after a
    // full combo"): the combo's end AtkSyutoRevEnd 0x50 (update RVA 0x510B70) plays his fall em80 0xE7 / 0xD6, lying
    // 0x03, then 0x0E, 128 frames from the belly (hips facing down, 11 cm) to standing (tools/lmt.py, 2026-10-26).
    { 0xB8BE60, { 0x58, 0x59, 0x58 }, 0x58, -1, -1, "Wesker", 0x2D, true, 0x0E },  // uEm80: cEm80ActDmgS, no death
    // The final fight's Wesker (uEm81, user 2026-10-26: "Jill's two throws do not work on him"): uEm80's actions in the
    // same slots, then uEmA2's from 0x7B (table read live, 151 actions), his motions from pawn\em\em80\motion\em80 (bank
    // 0; 1 em80_pr, 2 em80_face, 3 em80_pl), 30000 health; so uEm80's DmgS and getups. Out of a neck break (user: "on his
    // knees for the injection") his Hiza 0x67 after the getup: its init (RVA 0x51B460) opens the injection prompt in the
    // fight's room 0x1FA (RVA 0x50DAF0, handler RVA 0x50C520), kneels (em80 0x72), stays on his knees (0x73, 110 frames)
    // as many loops as its +0xD0 (a table by his health %: 1 above 75 %), then gets up (0x75).
    { 0xB8C300, { 0x58, 0x59, 0x58 }, 0x58, -1, -1, "final Wesker", 0x2D, true, 0x0E, 0x67 },  // uEm81
    // Lost in Nightmares' Wesker (uEmA2, user 2026-10-26: "everything for the DLC's one"): uEm80's actions in the same
    // slots, his motions from pawn\em\ema2\motion\ema2, which keeps em80's slots for them (tools/lmt.py, 2026-10-26: 0x03,
    // 0x0E, 0x23, 0x2D, 0x64-0x77, 0xD6, 0xD7, 0xE7 the same frames, hips and heights).
    { 0xB8C0B0, { 0x58, 0x59, 0x58 }, 0x58, -1, -1, "Lost in Nightmares' Wesker", 0x2D, true, 0x0E },  // uEmA2
    // The Uroboros (user, 2026-10-30: "Jill's two throws on it as on the other bosses"): uEm40 (the first one) and uEm41
    // (its arms and cores separate units), uEm40's actions (uEm41's table read live, 0x00-0x2B uEm40's): cEm40ActThreat
    // 0x03 / 0x23 / 0x24 (init RVA 0x4AF1F0 plays its layer 0 motion 0x003 through vfunc +0x260, update RVA 0x4AB410
    // ends with it: +0x388 & 4, then +0x1BA0 = 1; 0x23 asks Walk at once on anything but a uEm41, 0x24 asks Run 0x25 at
    // its end), cEm40ActDead 0x0E-0x11 / 0x33 (forced_death.cpp). Its banks D and E free (uEm41: 0-7 em40 / em41 lists).
    { 0xB7BD08, { 0x03, 0x24, 0x03 }, 0x0E, 0x0E, 0x11, "Uroboros", 0 },       // uEm40
    { 0xB7D160, { 0x03, 0x23, 0x03 }, 0x33, 0x33, 0x33, "Uroboros boss", 0 },  // uEm41: its end Dead 0x33
};
// The licker (uEm32; user, 2026-11-16: "Chris's animation is right now with the knife reversed, but the lickers play a kind of salto to
// dodge instead of taking the knife and being thrown off"): the dog's side of Leon's knife escape pinned by a dog (re4_pairs_shared_origin.lmt
// 24, tools/re4r_licker_pair.py: RE4 remake's chd2_grapple 0010 on its em3200 skeleton) carried by its DmgS 0x2C (else its DmgBlown 0x2F),
// ending standing (its Wait 0x00). For that pair only: not a class Jill's throw takes (the throws on it are RE6's counters).
constexpr PuppetClass kLickerPuppet = { 0xB79060, { 0x2C, 0x2F, 0x2C }, 0x3E, 0x3E, 0x41, "licker", 0x001 };
// The dogs (Adjule uEm30, vtable RVA 0xB77340; uEm31 0xB775A8, the same cEm30 actions; user, 2026-11-16: "the knife escape against
// the real dogs"): the dog's side of the same escape (re4_pairs_shared_origin.lmt 26, tools/re4r_dog_pair.py: re4r_dog.lmt 3 on em6000),
// carried by its DmgZuri (else DmgButtobi), its deaths DmgToDie / DieInstant; their indices read by name on the dog itself.
constexpr int kDogDogSide = 26;
PuppetClass g_dogPuppet{};
int PlayerActionNamed(uintptr_t p, const char* name);  // below
bool IsDogUnit(uintptr_t unit) {
    uintptr_t vtable = 0;
    return unit && mem::Read(unit, vtable) &&
           (vtable == reinterpret_cast<uintptr_t>(mem::Rva(0xB77340)) || vtable == reinterpret_cast<uintptr_t>(mem::Rva(0xB775A8)));
}
const PuppetClass* DogPuppet(uintptr_t dog) {
    uintptr_t vtable = 0;
    if (!IsDogUnit(dog) || !mem::Read(dog, vtable)) return nullptr;
    const int zuri = PlayerActionNamed(dog, "cEm30ActDmgZuri"), blown = PlayerActionNamed(dog, "cEm30ActDmgButtobi");
    const int toDie = PlayerActionNamed(dog, "cEm30ActDmgToDie"), instant = PlayerActionNamed(dog, "cEm30ActDieInstant");
    if ((zuri < 0 && blown < 0) || (toDie < 0 && instant < 0)) return nullptr;
    const int first = zuri >= 0 ? zuri : blown, second = blown >= 0 ? blown : zuri;
    const int die = toDie >= 0 ? toDie : instant;
    const int lo = toDie >= 0 && instant >= 0 ? std::min(toDie, instant) : die, hi = toDie >= 0 && instant >= 0 ? std::max(toDie, instant) : die;
    g_dogPuppet = { vtable - reinterpret_cast<uintptr_t>(mem::Base()), { first, second, first }, die, lo, hi, "dog", 0x001 };
    return &g_dogPuppet;
}
constexpr int kLickerDogSide = 24;
constexpr int kKneelLoops = 3;  // the final Wesker on his knees after a neck break: 3 loops of 0x73 (about 11 s)
std::atomic<const PuppetClass*> g_puppetClass{ &kPuppetClasses[0] };
std::atomic<int> g_puppetThen{ -1 };       // the driven puppet's action after its getup (-1: its AI)
std::atomic<uintptr_t> g_kneeling{ 0 };    // the final Wesker asked to kneel after a neck break (its loops not set yet)
std::atomic<DWORD> g_kneelingTick{ 0 };

void WatchKneel(uintptr_t e, int action) {
    if (action != 0x67) return;
    const DWORD now = GetTickCount();
    g_kneelingTick = now ? now : 1;
    g_kneeling = e;
}

const PuppetClass* PuppetClassOf(uintptr_t unit) {
    uintptr_t vtable = 0;
    if (!unit || !mem::Read(unit, vtable)) return nullptr;
    for (const PuppetClass& c : kPuppetClasses)
        if (vtable == reinterpret_cast<uintptr_t>(mem::Rva(c.vtable))) return &c;
    return nullptr;
}

void* LoadList(const char* archive, const char* path) {
    void* mgr = nullptr;
    if ((archive && !LoadWeaponArchive(archive)) || !mem::Read(reinterpret_cast<uintptr_t>(mem::Rva(0xE34580)), mgr) || !mgr)
        return nullptr;
    using ResLoadFn = void*(__fastcall*)(void* mgr, void* edx, void* type, const char* path, unsigned flags);
    void* res = nullptr;
    __try {
        res = reinterpret_cast<ResLoadFn>(mem::Rva(0x48B70))(mgr, nullptr, mem::Rva(0xE4B574), path, 1);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        res = nullptr;
    }
    uintptr_t vtable = 0;
    uint32_t state = 0;
    if (!res || !mem::Read(reinterpret_cast<uintptr_t>(res), vtable) || vtable != reinterpret_cast<uintptr_t>(mem::Rva(0xCB6114)) ||
        !mem::Read(reinterpret_cast<uintptr_t>(res) + 0x4C, state) || !(state & 1)) {
        LOG("wesker moves: motion list %s not available (%p, state %08X)", path, res, state);
        return nullptr;
    }
    LOG("wesker moves: motion list %s at %p", path, res);
    return res;
}

bool EnsureLists() {
    bool all = true;
    for (size_t k = 0; k < std::size(kLists); ++k) {
        if (!g_lists[k]) g_lists[k] = LoadList(kLists[k].archive, kLists[k].path);
        if (k < kRequiredLists) all = all && g_lists[k];
    }
    return all;
}

// A character's action list of kPlayerLists (the duo moves), loaded at its first use and kept.
void* PlayerListAt(int which) {
    if (which < 0 || which >= static_cast<int>(std::size(kPlayerLists))) return nullptr;
    if (!g_playerLists[which]) g_playerLists[which] = LoadList(kPlayerLists[which].archive, kPlayerLists[which].path);
    return g_playerLists[which];
}

bool BankLoaded(int bank) {
    for (size_t k = 0; k < std::size(kLists); ++k)
        if (kLists[k].bank == bank) return g_lists[k] != nullptr;
    return true;
}

// A motion list in a unit's bank (uModel::SetMotionList; players and enemies alike).
bool SetBank(uintptr_t unit, void* list, int bank) {
    using SetMotionListFn = void(__fastcall*)(void* model, void* edx, void* list, int slot);
    uintptr_t current = 0;
    if (mem::Read(unit + 0xA88 + 4 * bank, current) && current == reinterpret_cast<uintptr_t>(list)) return true;
    __try {
        reinterpret_cast<SetMotionListFn>(mem::Rva(0x1CCDD0))(reinterpret_cast<void*>(unit), nullptr, list, bank);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        LOG("wesker moves: bank %X of %08X not set", bank, static_cast<unsigned>(unit));
        return false;
    }
    return true;
}

bool InstallBanks(uintptr_t p) {
    for (size_t k = 0; k < std::size(kLists); ++k)
        if (g_lists[k] && !SetBank(p, g_lists[k], kLists[k].bank)) return false;
    return true;
}

bool RequestPlayer(uintptr_t p, uint32_t action) {
    using RequestFn = void(__fastcall*)(void* self, void* edx, int action, int a, int b, int c, int d);
    uintptr_t vtable = 0, fn = 0;
    if (!mem::Read(p, vtable) || !mem::Read(vtable + 0xDC, fn) || !fn) return false;
    __try {
        reinterpret_cast<RequestFn>(fn)(reinterpret_cast<void*>(p), nullptr, static_cast<int>(action), 0, 0, -1, 0);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
    return true;
}
}  // namespace

// swaps.cpp (borrowed movesets): another character's motion list, kept referenced, and a unit's bank.
void* LoadMotionList(const char* archive, const char* path) { return LoadList(archive, path); }
bool SetMotionBank(uintptr_t unit, void* list, int bank) { return SetBank(unit, list, bank); }

// Plays a move on player 1 (the request and the motion are taken at his next update).
bool PlayWeskerMove(int bank, uint16_t index, float begin = 0.0f);

// The named moves, for the parries and the dodge (parry.cpp...): 0 Wesker's guard, 1 Chris's counter on him, 2 Jill's
// throw, 3.. the dodges (DmgNot motions 0x14, 0x13, 0x18, 0x19, 0x26, 0x17).
bool PlayNamedMove(int move) {
    static constexpr struct { int bank; uint16_t index; } kNamed[] = {
        { kWeskerBank, 0x74 }, { kWeskerPlayerBank, 0x01 }, { kJillBank, 0x01 },
        { kWeskerBank, 0x14 }, { kWeskerBank, 0x13 }, { kWeskerBank, 0x18 }, { kWeskerBank, 0x19 }, { kWeskerBank, 0x26 },
        { kWeskerBank, 0x17 },
        { kWeskerBank, 0xD7 },  // 9: his rocket catch (cEm80ActRokeUke 0x66, init RVA 0x51B000 plays em80 0xD7)
        { kWeskerPlayerBank, 0x65 },  // 10: Sheva's counter on him (the RE6 parry's)
    };
    if (move < 0 || move >= static_cast<int>(std::size(kNamed))) return false;
    return PlayWeskerMove(kNamed[move].bank, kNamed[move].index);
}

// Turns player 1 towards a point (his facing quaternion +0x40, P+0x1024 and the aim yaw P+0x2A10, as movement.cpp).
void FacePlayerTowards(uintptr_t p, const float* point) {
    float pos[3]{};
    if (!p || !mem::SafeRead(reinterpret_cast<void*>(p + 0x30), pos, sizeof(pos))) return;
    const float yaw = std::atan2(point[0] - pos[0], point[2] - pos[2]);
    mem::Write(p + 0x2A10, yaw);
    mem::Write(p + 0x1024, yaw);
    const float quat[4] = { 0.0f, std::sin(yaw * 0.5f), 0.0f, std::cos(yaw * 0.5f) };
    mem::SafeWrite(reinterpret_cast<void*>(p + 0x40), quat, sizeof(quat));
}

// Whether player 1 is in a move's carrier action (the riposte of the parries, the dodge).
bool PlayerInWeskerMove(uintptr_t p) {
    uint32_t action = 0;
    return p && mem::Read(p + 0x10E0, action) && action == kCarrier;
}

// A move's motion id on player 1: its bank and slot, the pseudo banks resolved (em83act plays from bank 8, RE4's lists
// from the slots they were given); 0 when it cannot play.
uint32_t MoveMotion(int bank, uint16_t index) {
    if (bank == kRe6MeleeBank)  // index 0xFFFF: the test's choice
        return (static_cast<uint32_t>(kJill2ActBank) << 8) |
               (index == 0xFFFF ? static_cast<uint32_t>(g_re6TestIndex.load()) : static_cast<uint32_t>(index));
    // RE9's moves and RE4 Remake's grab moves: their own lists in the borrowed bank (PlayWeskerMove; user, 2026-11-29: no room left in
    // Chris's lists for their 66 / 94 motions).
    if (bank == kRe9Bank || bank == kRe4rGrabBank)
        return (static_cast<uint32_t>(kJill2ActBank) << 8) |
               (bank == kRe9Bank && index == 0xFFFF ? static_cast<uint32_t>(g_re9TestIndex.load()) : static_cast<uint32_t>(index));
    if (bank >= kRe4LeonBank && bank <= kRe6EvadeBank) return ForeignMotion(bank - kRe4LeonBank, index);
    if (bank == kRe3DodgeBank) return ForeignMotion(4, index);
    if (bank == kRe4rCrouchBank) return Re4rCrouchMotion(index, false);
    if (bank == kTacticalBank) return TacticalReloadMotion(index, false);
    if (bank == kClimbBank) return ClimbMotion(index, false);
    if (bank == kRe9Bank) return Re9Motion(index == 0xFFFF ? static_cast<uint16_t>(g_re9TestIndex.load()) : index, false);
    return (static_cast<uint32_t>(bank == kJill1ActBank || bank == kJoshActBank || PlayerListBank(bank) || bank == kHandgunListBank
                                      ? kJill2ActBank
                                      : bank)
            << 8) |
           index;
}

bool PlayWeskerMove(int bank, uint16_t index, float begin) {
    const uintptr_t p = actors::InGame() ? actors::Player(0) : 0;
    if (!p || !EnsureSetMotionHook() || !EnsureLists() || !InstallBanks(p)) return false;
    uint32_t motion = 0;
    if (bank == kRe9Bank || bank == kRe4rGrabBank) {
        uint32_t count = 0;
        void* const list = bank == kRe9Bank ? Re9MovesList(count) : Re4rGrabMovesList(count);
        const uint32_t which = MoveMotion(bank, index) & 0xFF;
        if (!list || which >= count || !SetBank(p, list, kJill2ActBank)) return false;
        motion = MoveMotion(bank, index);
    } else if ((bank >= kRe4LeonBank && bank <= kRe6EvadeBank) || bank == kRe3DodgeBank || bank == kRe4rCrouchBank || bank == kTacticalBank ||
               bank == kClimbBank) {
        motion = MoveMotion(bank, index);
        if (!motion) return false;
    } else if (bank == kJill1ActBank) {
        if (!g_jill1ActList) g_jill1ActList = LoadList("uEm83", "pawn\\em\\em83\\motion\\em83act");
        if (!g_jill1ActList || !SetBank(p, g_jill1ActList, kJill2ActBank)) return false;
        bank = kJill2ActBank;
    } else if (bank == kJoshActBank) {
        void* const josh = JoshActionList();
        if (!josh || !SetBank(p, josh, kJill2ActBank)) return false;
        bank = kJill2ActBank;
    } else if (PlayerListBank(bank)) {
        void* const list = PlayerListAt(PlayerListIndex(bank));
        if (!list || !SetBank(p, list, kJill2ActBank)) return false;
        if (!LendMovesetForTrainerMove(kPlayerLists[PlayerListIndex(bank)].loanSet, kCarrier))
            LOG("wesker moves: %s's effects and sounds not lent", kPlayerLists[PlayerListIndex(bank)].path);
        bank = kJill2ActBank;
    } else if (bank == kHandgunListBank) {
        uint8_t female = 0;
        mem::Read(p + 0x1AF8, female);
        void*& list = g_handgunLists[female ? 1 : 0];
        if (!list) list = LoadList("uWp02", female ? "pawn\\pl\\pl01\\motion\\pl01wp02" : "pawn\\pl\\pl00\\motion\\pl00wp02");
        if (!list || !SetBank(p, list, kJill2ActBank)) return false;
        bank = kJill2ActBank;
    } else if (bank == kRe6MeleeBank) {
        uint32_t count = 0;
        void* const list = Re6MeleeList(count);
        const uint32_t which = index == 0xFFFF ? static_cast<uint32_t>(g_re6TestIndex.load()) : index;
        if (!list || which >= count || !SetBank(p, list, kJill2ActBank)) return false;
        motion = MoveMotion(kRe6MeleeBank, index);
    } else if (!BankLoaded(bank)) {
        LOG("wesker moves: the motion list of bank %X is not loaded", bank);
        return false;
    }
    g_pendingBegin = begin;
    g_pendingMotion = motion ? motion : (static_cast<uint32_t>(bank) << 8) | index;
    const DWORD now = GetTickCount();
    g_pendingSince = now ? now : 1;
    g_bossMoveStart = now ? now : 1;
    EnsurePlayerVoiceHook();
    if (!RequestPlayer(p, kCarrier)) {
        g_pendingMotion = 0;
        return false;
    }
    LOG("wesker moves: player 1 plays %X (carrier action %X)", g_pendingMotion.load(), kCarrier);
    return true;
}

// A Majini thrown by Jill's throw or the beta back throw lands on its back, head towards player 1 (opposite its facing),
// but its AI then picks the face-down states (RiseFaceDown 0x6B after BackHoldDmg, DmgAtFaceDown 0x83, DeadFaceDown
// 0x8E) whose motions want the head along its facing: the blend spun the body 180 degrees (user 2026-10-22; recorded:
// head direction flipped within 12 frames of the getup). While it lies there its face-down motions play their face-up
// twins (cEm10 bank 5, recorded pairs: getups 0x555 / 0x557 -> 0x554 / 0x556 of RiseFaceUp 0x6A, death 0x553 -> 0x552,
// hit on the ground 0x53D -> 0x53C), the state and its timing kept (RiseFaceUp itself stood it up at once: its init
// skips the wait for a Majini above half health, RVA 0x820244..).
bool FaceDownMotion(uint32_t m) { return m == 0x53D || m == 0x553 || m == 0x555 || m == 0x557; }
bool FaceUpMotion(uint32_t m) { return m == 0x53C || m == 0x552 || m == 0x554 || m == 0x556; }
uintptr_t g_faceUp[8] = {};  // game thread: Majini lying on their back after a throw
int g_faceUpNext = 0;

uint32_t FaceUpTwin(uintptr_t unit, uint32_t motion) {
    int slot = -1;
    for (int i = 0; i < 8; ++i)
        if (g_faceUp[i] == unit) slot = i;
    if (slot < 0) {
        if (!FaceDownMotion(motion)) return motion;
        uint32_t current = 0;
        mem::Read(unit + 0x384, current);
        current &= 0xFFFF;
        const uint32_t pair = g_pairMotion.load(std::memory_order_relaxed) & 0xFFFF;
        const bool thrown = current == kJillThrownMotion || current == kJill2VictimMotion ||
                            (BetaBackThrowOn() && (current == 0x604 || current == 0x640)) ||
                            (pair && current == pair && !PairEndsFaceDown(g_pairMotionVictim.load()) &&
                             !LyingFaceDown(unit));  // an RE4 pair's side: as it lies (user, 2026-11-12: RE4 Remake's suplex killed at its
                                                     // landing died on its back - upside down then, it ends on its belly)
        if (!thrown) return motion;
        slot = g_faceUpNext;
        g_faceUpNext = (g_faceUpNext + 1) % 8;
        g_faceUp[slot] = unit;
    }
    if (FaceDownMotion(motion)) {
        LOG("wesker moves: Majini %08X on its back: motion %X -> %X", static_cast<unsigned>(unit), motion, motion - 1);
        return motion - 1;
    }
    if (!FaceUpMotion(motion)) {  // up again (or blown off): its own motions
        uint32_t action = 0;
        mem::Read(unit + 0x10E0, action);
        LOG("wesker moves: Majini %08X no longer on its back: motion %X (action %X)", static_cast<unsigned>(unit), motion,
            action);
        g_faceUp[slot] = 0;
    }
    return motion;
}

// Actor SetMotion hook (swaps.cpp): player 1's first layer 0 motion after a move's request becomes the move's.
bool PlagaBitePoseUnit(uintptr_t unit);  // below: the parried plaga's Majini or jaw while it is held
uint32_t WeskerMoveMotion(uintptr_t unit, uint32_t layer, uint32_t motion) {
    // The parried plaga held in its bite's pose (user, 2026-11-16: "still back at 46: freeze it at the moment of the animation where it
    // catches Chris, without Chris synchronised, so he is not touched"): its EatStart motion (Majini 0x814, its jaw 0x14) replaced by
    // AtkPlagaEat's (0x818 / 0x18) while it stays in its EatStart action (no catch), held at kPlagaBiteFrame.
    // Off since 2026-11-16 (user: the bite's frame 5 "too low now: some fifteen frames earlier" = EatStart's end, kPlagaOpenFrame).
    constexpr bool kPlagaBitePose = false;
    if (kPlagaBitePose && layer == 0 && unit && (motion & 0xFF) == 0x14 && ((motion & 0xFFFF) == 0x814 || (motion & 0xFFFF) == 0x14) &&
        PlagaBitePoseUnit(unit)) {
        LOG("wesker moves: the parried parasite's unit %08X motion %X -> its bite's", static_cast<unsigned>(unit), motion);
        return (motion & ~0xFFu) | 0x18;
    }
    if (layer == 0 && unit && unit == g_straightBlowUnit.load(std::memory_order_relaxed)) {
        if (static_cast<int32_t>(GetTickCount() - g_straightBlowTick.load()) > 3000) {
            g_straightBlowUnit = 0;
        } else {
            const uint32_t m = motion & 0xFFFF;
            const uint32_t straight = m == 0x528 || m == 0x52C || m == 0x52E || m == 0x534   ? 0x52Au
                                      : m == 0x529 || m == 0x52D || m == 0x52F || m == 0x535 ? 0x52Bu
                                                                                           : 0u;
            if (straight) {
                LOG("wesker moves: enemy %08X blow-off motion %X -> %X (straight)", static_cast<unsigned>(unit), motion, straight);
                return (motion & ~0xFFFFu) | straight;
            }
        }
    }
    if (layer == 0 && unit && unit == g_forcedMotionUnit.load(std::memory_order_relaxed)) {
        g_forcedMotionUnit = 0;
        if (static_cast<int32_t>(GetTickCount() - g_forcedMotionTick.load()) < 500) {
            LOG("wesker moves: enemy %08X motion %X -> %X (forced)", static_cast<unsigned>(unit), motion, g_forcedMotion.load());
            g_forcedStartUnit = g_forcedMotionStart.load() > 0.0f ? unit : 0;
            return g_forcedMotion.load();
        }
    }
    if (layer == 0 && unit && unit == g_puppet.load(std::memory_order_relaxed)) {
        const uint32_t puppet = g_puppetMotion.exchange(0);
        if (puppet) {
            LOG("wesker moves: %s %08X motion %X -> %X (phase %d)", g_puppetClass.load()->name, static_cast<unsigned>(unit),
                motion, puppet, g_puppetPhase.load());
            if (g_puppetPhase.load() == 4) {  // its death plays lying: its own again
                g_puppet = 0;
                g_puppetPhase = 0;
            }
            return puppet;
        }
    }
    if (layer == 0 && unit) motion = FaceUpTwin(unit, motion);
    if (layer == 0 && unit && g_groundRoll.load(std::memory_order_relaxed) && unit == actors::Player(0)) {
        uint32_t action = 0;
        uintptr_t list = 0;
        const bool asked = static_cast<int32_t>(GetTickCount() - g_groundRollAsked.load()) < 500;
        if (g_groundGetupStyle.load(std::memory_order_relaxed) == 0 && mem::Read(unit + 0x10E0, action) && action == 0x97 &&
            (asked || Player1RunHeld()) && StaminaAllows() && g_ema2PlayerList &&
            mem::Read(unit + 0xA88 + 4 * kPlayerRollBank, list) && list == reinterpret_cast<uintptr_t>(g_ema2PlayerList)) {
            g_groundRollAsked = 0;
            LOG("wesker moves: player 1 getup 97: motion %X -> %X (the DLC back roll)", motion, kGroundRollMotion);
            return kGroundRollMotion;
        }
    }
    const bool quickAcrobatic = g_groundRoll.load(std::memory_order_relaxed) && g_groundGetupStyle.load(std::memory_order_relaxed) == 2 &&
                                (static_cast<int32_t>(GetTickCount() - g_groundRollAsked.load()) < 1500 ||
                                 static_cast<int32_t>(GetTickCount() - g_bellyRollAsked.load()) < 1500);
    if (layer == 0 && unit && (g_acrobaticGetup.load(std::memory_order_relaxed) || quickAcrobatic) && unit == actors::Player(0)) {
        uint32_t action = 0, list = 0;
        // Dying: the game's own getup then (user, 2026-11-12). At 1 health: the posture byte (P+0x1E2D 2) comes only once he stands
        // (user: "it played when an Executioner threw me down dying"; logged: the getup 97, then the dying wait 0x328).
        uint8_t posture = 0;
        int16_t health = 0;
        if (mem::Read(unit + 0x10E0, action) && (action == 0x97 || action == 0x98) && mem::Read(unit + 0x1E2D, posture) && posture != 2 &&
            mem::Read(unit + 0x1364, health) && health > 1 &&
            LyingFaceDown(unit)) {
            // Face down: the island laser room's getup of Leon (RE4 pl00:75: he leans on an arm, flips, ends crouched; re4_leon_moves 0x1C;
            // user, 2026-11-19: "the acrobatic getup only works on the back").
            if (const uint32_t leon = MoveMotion(kRe4LeonBank, 0x1C)) {
                LOG("wesker moves: player 1 getup %X face down: motion %X -> %X (Leon's laser getup)", action, motion, leon);
                return leon;
            }
        }
        if (mem::Read(unit + 0x10E0, action) && (action == 0x97 || action == 0x98) && mem::Read(unit + 0x1E2D, posture) && posture != 2 &&
            mem::Read(unit + 0x1364, health) && health > 1 &&
            mem::Read(unit + 0xA88 + 4 * kPlayerJillDamageBank, list) && list == reinterpret_cast<uintptr_t>(g_jillDamageList) &&
            list) {
            const uint32_t jill = (static_cast<uint32_t>(kPlayerJillDamageBank) << 8) | (action == 0x97 ? 0x06 : 0x07);
            LOG("wesker moves: player 1 getup %X: motion %X -> %X (Jill)", action, motion, jill);
            return jill;
        }
    }
    if (layer == 0 && unit && unit == g_thrownUnit.load(std::memory_order_relaxed) && (motion == 0x604 || motion == 0x640)) {
        if (static_cast<int32_t>(GetTickCount() - g_thrownSince.load(std::memory_order_relaxed)) < 1000) {
            const uint32_t thrown = g_thrownMotion.load(std::memory_order_relaxed);
            LOG("wesker moves: Majini %08X motion %X -> %X (Jill thrown)", static_cast<unsigned>(unit), motion, thrown);
            return thrown;
        }
    }
    const uint32_t pending = g_pendingMotion.load(std::memory_order_relaxed);
    if (!pending || layer != 0 || unit != actors::Player(0)) return motion;
    const DWORD since = g_pendingSince.load(std::memory_order_relaxed);
    g_pendingMotion = 0;
    // Signed: "| 1" stamps once gave -1 = 49 days within the same tick (every other move played the carrier's own
    // emotion: speech and a turn, user 2026-10-22; parry.cpp Stamp).
    if (static_cast<int32_t>(GetTickCount() - since) > 500) return motion;
    uint32_t action = 0;
    mem::Read(unit + 0x10E0, action);
    LOG("wesker moves: layer 0 motion %X -> %X (action %X)", motion, pending, action);
    g_beginNow = g_pendingBegin.load(std::memory_order_relaxed);
    return pending;
}

// ---- Attacks (user, 2026-10-22: on Chris the motions hit nobody and leave him open, while Wesker's own actions hurt
// and make him invincible: the motion carries neither). The trainer adds both: while a move's motion plays on player
// 1's layer 0 (P+0x384, frame +0x398, length +0x39C) every enemy within reach in front is hit once during the move's
// window (damage on its health +0x1364, the kill credited to player 1's pad +0x136C as OnHit does, then the move's
// reaction: a Majini blown off as by a shotgun; Jill DmgBlowL 0x19, or DmgKnockDown 0x1B for the sweep; Wesker DmgS
// 0x58; others none), and player 1's hits are refused for the whole move (reaction, damage and blood:
// WeskerMoveInvulnerable, asked by player.cpp and quick_knife.cpp).
// Jill's throw (user: free melee and the melee swap; no fallback for now, to see what it does on each enemy first):
// the nearest enemy within 3 m is put 70 cm in front of player 1, its back to him, while he plays the throw; a Majini
// goes in BackHoldDmg 0x9C (motion 0x604: the beta "thrown" motion with melee.beta_back_throw on, else the game's elbow
// reaction; the action ends lying, 0x6B); its damage comes near the end, with the knock down of Jill / Wesker's
// reaction. Without an enemy near, the throw plays on the spot.
// On Jill it is the game's own throw: her Caught 0x27 (cEm83ActCaught, init RVA 0x536EF0) requested with player 1 as
// the other unit (the enemy RequestAction RVA 0x759030 stores its 3rd argument in the action +0xC; Caught checks it is
// a uPlayer) puts player 1 on her (her position + an offset along her facing, his yaw hers + a constant), plays her
// motion 0x23 and starts his event cEm83PlEvent_Catch (bank F = em83evt, motion 0xF01), synchronised; she ends lying.
// She is first turned towards player 1 so that he does not jump around her.
// On a Majini (user: "the native animations", not the beta one): Jill's own thrown motion em83dmg 0x23, made to play
// with player 1's 0xE01 the way Caught does it: the Majini gets em83dmg in its free bank E, is put on player 1's origin
// turned to his yaw + pi (Caught: both at her position + 100 cm along her facing, him at her yaw + pi; her motion keeps
// her body 102 cm behind that origin), its collision off (RVA 0x44D2A0(0), as Caught's init; its exit: 0x44D310 /
// 0x44D2A0(1) / 0x44D2D0, done here when the Majini leaves BackHoldDmg) and its cObjAdj contacts dropped (player.cpp:
// it pushed him away), its motion speed player 1's, and requested BackHoldDmg 0x9C, whose motion 0x604 / 0x640 the
// SetMotion hook turns into 0xE23. A lethal throw leaves it 1 health until it lies, then DeadFaceUp (user-verified).
// (Chris's counter on Wesker is the RE6 parry's riposte, not a free melee move - user.)
}  // namespace features

namespace features {
bool MajiniBlowOff(uintptr_t enemy, uintptr_t player);  // parry.cpp: blown off (dead at 0 health when it lands)
bool MajiniBlowOffFrom(uintptr_t enemy, const float* from, uint32_t part);  // parry.cpp: the same from a point
bool MajiniDieNow(uintptr_t enemy);                      // parry.cpp
bool ForceMajiniState(uintptr_t enemy, int state);       // parry.cpp: 7 = Recul + Leg
bool MajiniFlinch(uintptr_t enemy);                      // parry.cpp: a knife-like flinch on the head, no prompt
bool EnemyOnGround(uintptr_t enemy);                     // knife.cpp: falls, hit on the ground (not getting up)
void AllowBigBlowOff(uintptr_t enemy);                   // parry.cpp: the next blow-off of a big Majini goes through
bool IsMajiniEnemy(uintptr_t enemy);                     // parry.cpp
bool FlyingEnemy(uintptr_t enemy);                       // forced_death.cpp
const char* UnitClassName(uintptr_t object);             // parry.cpp: DTI class name
bool EnsureCommonEffectsHook();                          // quick_knife.cpp: the blood hook
bool EnemyIsDown(uintptr_t enemy);                       // knife.cpp: a Majini down, kneeling or falling
bool EnsurePlayerContactHook();                          // player.cpp: cObjAdj contacts (the thrown Majini dropped)
void TickJillVictim();                                   // below: Jill in Chris's side of her second throw
bool EnsureEnemyActionHook();                            // action_log.cpp: enemy requests (the thrown Executioner)
bool EnsureGrabRefusalHook();                            // grabs.cpp: no grab on player 1 during a move
void CounterPunchLands(uintptr_t enemy);                 // parry.cpp: the RE6 parry's damage and state
bool StartCombatMove(int k, uintptr_t forced = 0, bool chained = false);  // below: `forced` = its target (the throw parry)
void NotePaid();                            // below: the move just started paid now
float DodgeCostOf(const char* id);  // below: a dodge's stamina slider ("Endurance stricte"), -1 = the refill held only
bool ReactToMeleeHit(uintptr_t p, uintptr_t enemy, int reaction, bool ownDeath);  // below: the free melee table's

bool GuardRiposteActive(uintptr_t player);              // below: the parry's guard

bool MajiniHoldsStealable(uintptr_t target);  // below: a Majini holding a weapon to strike with
bool BigEnemyClass(uintptr_t enemy);          // knife.cpp: Executioners, chainsaw, Gatling, fat man, giant
// Below: the environmental execution an obstacle near `enemy` allows (its plan g_envPlan), else -1.
int EnvExecutionFor(uintptr_t p, uintptr_t enemy, int only = -1, float tolerance = -1.0f, bool quiet = false);
int EnvHeightFor(uintptr_t p, float tolerance, int only, uintptr_t onlyEnemy, bool quiet);  // below: the same from a height
int EnvCachedWall(uintptr_t enemy);  // below: the game thread's plan against an obstacle for that staggered enemy, -1 none
bool EnsurePadQueryHooks();  // quick_knife.cpp: its pad query hook, the game thread's tick

namespace {
// The knife drawn by the parry's press stayed equipped through the guard and had to be put away after it (user,
// 2026-10-23: "he must find his weapon right away"). The knife aim equips the knife slot (cItem +0x18 grid 9) with
// cItemManager::Equip (RVA 0x84D480, thiscall(grid) ret 4: the new item's +0x1C = 1, the previous weapon's = 2); while
// the guard plays, the previous weapon is equipped again the same way and given its motions, without the weapon change
// action (the player update draws the item whose +0x1C is 1 when it changes, MODLOG session 8).
void GunBackFromKnife(uintptr_t p) {
    int knife = -1;
    uint32_t previous = 0xFF;
    for (int k = 0; k < 24; ++k) {
        const uintptr_t record = p + 0x21A4 + 0x30 * k;
        uint32_t id = 0, grid = 0, state = 0;
        if (!mem::Read(record + 4, id) || !(id & 0xFFFF) || !mem::Read(record + 0x18, grid) || !mem::Read(record + 0x1C, state))
            continue;
        if (state == 1 && grid == 9) knife = k;
        if (state == 2 && grid <= 8) previous = grid;
    }
    if (knife < 0 || previous == 0xFF) return;
    // Its weapon motions too (bank 5 kept the knife's: user, no weapon while walking and the knife guard when aiming):
    // Player::SetWeaponMotion (RVA 0x75A7A0, thiscall(record key, slot) ret 8) installs the list of the item in hand
    // (key 0xE) in slot 5, as the weapon change does (quick_knife.cpp).
    __try {
        reinterpret_cast<void(__fastcall*)(void*, void*, uint32_t)>(mem::Rva(0x84D480))(reinterpret_cast<void*>(p + 0x21A0),
                                                                                        nullptr, previous);
        reinterpret_cast<void(__fastcall*)(void*, void*, int, int)>(mem::Rva(0x75A7A0))(reinterpret_cast<void*>(p), nullptr,
                                                                                        0xE, 5);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return;
    }
    LOG("wesker moves: guard riposte: knife put away, weapon of grid %u equipped again with its motions", previous);
}

// RE6's knife pairs (the knife counter, the throat cut): the knife slot equipped for the move as the parry draws it (cItemManager::Equip,
// grid 9: the player update draws the item whose +0x1C becomes 1), the previous weapon given back at its end (GunBackFromKnife). None
// without a knife in the slot.
// The knife held reversed (user, 2026-11-10: "Chris holds it the right way up but he must have it reversed for this move and for the
// knife Leg Back"): the knife Ground and the throat cut.
// Leon's knife escape from Mendez too (user, 2026-11-14: "the knife's orientation is wrong: turned over as for RE6's knife executions").
bool ReverseGripMove(const char* id) {
    return std::strcmp(id, "melee.free_re6_ground_attack_knife") == 0 || std::strcmp(id, "melee.free_re6_common_throat_cut") == 0 ||
           std::strcmp(id, "melee.free_leon_r_escape_knife_mendez") == 0 || std::strcmp(id, "melee.free_leon_r_escape_knife_dog") == 0 ||
           std::strcmp(id, "melee.free_leon_r_grab_parry_b") == 0 ||  // the parasite's eating parried (user, 2026-11-15)
           std::strcmp(id, "melee.free_leon_r_grab_parry") == 0 ||  // its A variant since 2026-11-16 (user: "the knife reversed too")
           std::strcmp(id, "melee.ndesu_grab_knife") == 0;  // the Ndesu's grab's knife escape (user, 2026-11-22: "the knife reversed")
}

// RE6's weapon joint (bone 9, the right hand's weapon holder) by frame of the RE6 moves that move it (tools/export_re6_weapon_joint.py,
// DataDir\motions\re6_weapon_joint.txt; user, 2026-11-10: the two-handed second blow, "Chris slides the rifle to strike with the stock:
// the second hand is in the void", and "the two-handed Ground has the same problem"): n° 3 (AcA 06: 63 degrees, 12 cm), n° 13 (AcA 2E:
// 45 degrees, 38 cm); n° 14 / 29 too (the knife's reverse grip, AcA 30 / 5C) but those keep the user's own grip (ReverseGripMove).
// Read once, a key (quaternion, position) per frame.
struct WeaponJointFrames {
    int index = -1;
    std::vector<std::array<float, 7>> frames;
};
std::vector<WeaponJointFrames> g_weaponJoints;
std::atomic<bool> g_weaponJointsLoaded{ false };

void LoadWeaponJoints() {
    if (g_weaponJointsLoaded.load()) return;
    std::ifstream f(logx::DataDir() + L"\\motions\\re6_weapon_joint.txt");
    std::string line;
    while (std::getline(f, line)) {
        int index = 0, frames = 0;
        std::array<float, 7> v{};
        if (sscanf_s(line.c_str(), "move %d %d", &index, &frames) == 2) {
            g_weaponJoints.push_back({ index, {} });
        } else if (!g_weaponJoints.empty() &&
                   sscanf_s(line.c_str(), "%f %f %f %f %f %f %f", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5], &v[6]) == 7) {
            g_weaponJoints.back().frames.push_back(v);
        }
    }
    LOG("wesker moves: RE6's weapon joint for %u move(s)%s", static_cast<unsigned>(g_weaponJoints.size()),
        g_weaponJoints.empty() ? " (no DataDir\\motions\\re6_weapon_joint.txt: tools/export_re6_weapon_joint.py)" : "");
    g_weaponJointsLoaded = true;
}

const WeaponJointFrames* WeaponJointFor(int index) {
    if (!g_weaponJointsLoaded.load()) return nullptr;
    for (const WeaponJointFrames& w : g_weaponJoints)
        if (w.index == index && !w.frames.empty()) return &w;
    return nullptr;
}

bool Re6KnifePair(const char* id) {
    return std::strcmp(id, "melee.free_re6_common_knife_counter") == 0 || std::strcmp(id, "melee.free_re6_common_throat_cut") == 0;
}
// The moves played with a knife in hand (KnifeIntoHand at their start, the weapon before given back at their end): RE6's knife pairs and
// Leon's knife escape (RE4 Remake; "Désaisie au couteau").
// The knife parry's riposte (parry.cpp): Leon's perfect parry, the knife in hand too - the one in hand, else the sheath's (never the
// inventory's: user, 2026-11-12).
constexpr const char* kPerfectParryId = "melee.free_leon_r_parry_just";
bool KnifeInHandMove(const char* id) {
    return Re6KnifePair(id) || Re4rDecapMove(id) || std::strncmp(id, "melee.free_re9_axe_parry", 24) == 0 ||
           std::strncmp(id, "melee.free_re9_axe_escape", 25) == 0 || std::strcmp(id, "melee.free_leon_r_escape_knife") == 0 ||
           std::strcmp(id, "melee.free_leon_r_escape_knife_mendez") == 0 || std::strcmp(id, "melee.free_leon_r_escape_knife_dog") == 0 ||
           std::strcmp(id, "melee.free_leon_r_grab_parry_b") == 0 || std::strcmp(id, "melee.free_leon_r_grab_parry") == 0 ||
           std::strcmp(id, kPerfectParryId) == 0 ||
           std::strcmp(id, "melee.free_knife_repair_anim") == 0 || std::strcmp(id, "melee.ndesu_grab_knife") == 0 ||
           std::strncmp(id, "melee.ndesu_climb_", 18) == 0;
}

// Moves played with player 1's weapon hidden (user, 2026-11-10, the machete disarm: "not Chris's knife: hide all of Chris's weapons, he kills
// the enemy with its own weapon"): the weapon in hand's drawn bit (item +5, 0x08) cleared every frame of the move, given back at its end
// if it was drawn (as the cranks and the rocket catch do); player.cpp's "Arme toujours visible" stands aside (TrainerMoveHidesWeapon).
// The armed-zombie counters and the weapon steal too (user, 2026-11-10: "hide the weapon in Chris's hand and attach the enemy's to it").
bool HidesWeaponMove(const char* id) {
    return std::strcmp(id, "melee.free_re6_common_machete_counter") == 0 || std::strcmp(id, "melee.free_re6_common_club_counter_1") == 0 ||
           std::strcmp(id, "melee.free_re6_common_club_counter_2") == 0 || std::strcmp(id, "melee.free_re6_common_weapon_steal") == 0;
}
std::atomic<bool> g_moveHidesWeapon{ false };
uintptr_t g_moveHiddenWeapon = 0;
bool g_moveWeaponWasDrawn = false;

void HideMoveWeapon(uintptr_t p) {
    uintptr_t weapon = 0;
    uint8_t flags = 0;
    if (!p || !mem::Read(p + 0x2634, weapon) || !weapon || !mem::Read(weapon + 5, flags)) return;
    if (!g_moveHidesWeapon.load() || weapon != g_moveHiddenWeapon) {
        g_moveWeaponWasDrawn = (flags & 0x08) != 0;
        g_moveHiddenWeapon = weapon;
        g_moveHidesWeapon = true;
    }
    if (flags & 0x08) mem::Write<uint8_t>(weapon + 5, static_cast<uint8_t>(flags & ~0x08));
}

void ShowMoveWeapon(uintptr_t p) {
    if (!g_moveHidesWeapon.exchange(false)) return;
    uintptr_t weapon = 0;
    uint8_t flags = 0;
    if (g_moveWeaponWasDrawn && p && mem::Read(p + 0x2634, weapon) && weapon == g_moveHiddenWeapon && mem::Read(weapon + 5, flags) &&
        !(flags & 0x08))
        mem::Write<uint8_t>(weapon + 5, static_cast<uint8_t>(flags | 0x08));
    g_moveHiddenWeapon = 0;
}

// RE6's weapon steals (user, 2026-11-10: "Chris steals its weapon and hits it with it: hide Chris's weapon in hand and attach the enemy's
// to it"): the pair's Majini's weapon (+0x1B6C) drawn in player 1's hand from the frame RE6 hands it over (recorded in RE6: its parent
// the player's from frame 135 of the second club counter, 85 of the weapon steal) to the move's end, when it is the Majini's again
// (RE6 drops it there). player.cpp computes its world matrix from his joint of the hand that held it (8 right, 13 left: the pair is
// mirrored for a left-handed Majini), its parent left to the Majini.
uintptr_t g_stolenFrom = 0;  // the Majini whose weapon player 1 holds (render thread)
void TickStolenWeapon(uintptr_t p);  // below (g_active)
float StealFrame(const char* id) {
    // The first counter too (user, 2026-11-11: "he takes the axe when he strikes, a little after the elbow"; RE6 kept it the zombie's
    // there): his elbow at ~110, his right arm's fast swing 126-128 (the blow, re6_melee 172's arms): taken at 118, then "it must attach
    // 1 s earlier" (user, 2026-11-11): 58.
    if (std::strcmp(id, "melee.free_re6_common_club_counter_1") == 0) return 58.0f;
    // The player's right hand grips the zombie's weapon before RE6 hands it over (its IK flags, research/re6_special_counters: bone 250's
    // second flag 16 and bone 253's weight - 19-69 in the first counter, 90-139 in the second, 17-85 in the steal, the hand-over where the
    // grip ends): taken when the hand grips it (user, 2026-11-11: "on the steal too it attaches too late"). The second: 90, then "too
    // late on the second (the one without the elbow)": its left hand takes it first (bone 250's first flag 13 from 28; measured on re6_melee
    // 174 / 175, the left hand 5-11 cm from the zombie's weapon hand on 39-48, then the zombie pushed away with the weapon left to him),
    // the right one at 90 (StealRightFrame): taken at 42.
    if (std::strcmp(id, "melee.free_re6_common_club_counter_2") == 0) return 42.0f;
    // RE6 hands it over at ~85, just after the blow at 80 - which kills the Majini here, and a dead Majini lets its weapon go (user,
    // 2026-11-10: "on the steal the weapon stays in the enemy's hand"; logged: never taken): taken at 78, before the blow; then at the
    // hand's grip, 18.
    if (std::strcmp(id, "melee.free_re6_common_weapon_steal") == 0) return 18.0f;
    return -1.0f;
}

// The first armed-zombie counter's elbow in the zombie's head (re6_melee 172 / 173: his right elbow fastest at 51-52, 10-14 cm from its head
// on 54-56): its blow's sound alone at 54 (no move: never).
int Re9WallMiddleBlow(const char* id);  // below: RE9's wall stamps' middle blow (frame), -1 none
// The knife repair's sharpening sounds (user, 2026-11-17): RE9's own (research/re9/sharpen_sound.py / sharpen_sound2.py: the axe's
// trigger table "@Sound/Wwise/wp4000_sfx.sbnk" maps 1141_Sharpen's triggers - f7e09a96 at frames 58 / 84 / 143 / 169, 2337c4f8 at 23 /
// 255 - to Wwise events 4a09fde5, the blade's strokes, 8 takes, and 1d6c0837, 4 takes), DataDir\sounds\re9_sharpen_stroke_<1-8>.wav and
// re9_sharpen_grab_<1-4>.wav (never in git), a take drawn at random each time.
void PlaySharpenCue(bool stroke) {
    static wav::Sound strokes[8], grabs[4];
    static bool loaded[12]{}, tried = false;
    if (!tried) {
        tried = true;
        for (int i = 0; i < 12; ++i) {
            std::string error;
            const std::wstring name = i < 8 ? L"re9_sharpen_stroke_" + std::to_wstring(i + 1) + L".wav"
                                            : L"re9_sharpen_grab_" + std::to_wstring(i - 7) + L".wav";
            loaded[i] = (i < 8 ? strokes[i] : grabs[i - 8]).Load(name.c_str(), 1.0f, error);
            if (!loaded[i]) LOG("knife repair: %ls not loaded (%s)", name.c_str(), error.c_str());
        }
    }
    const int first = stroke ? 0 : 8, count = stroke ? 8 : 4;
    int pick = first + static_cast<int>(GetTickCount() % static_cast<DWORD>(count));
    for (int k = 0; k < count && !loaded[pick]; ++k) pick = first + (pick - first + 1) % count;
    if (!loaded[pick]) return;
    (pick < 8 ? strokes[pick] : grabs[pick - 8]).Play();
}
float SoundOnlyBlowFrame(const char* id) {
    if (const int middle = Re9WallMiddleBlow(id); middle >= 0) return static_cast<float>(middle);
    return std::strcmp(id, "melee.free_re6_common_club_counter_1") == 0 ? 54.0f : 1.0e9f;
}

// Leon's knife escapes (RE4 Remake; user, 2026-11-16: "no knife sound when the knife goes into the throat", the licker's, "maybe the same
// against the Ganados and the Executioner"): the frame the blade goes in, where his right hand's thrust stops (Chris's joint 9 on
// re4r_leon_grab_moves 0 / 11 / 12, scratchpad knife_stab_frames.py: the Ganado's 15 cm/f at 36 slowing to 7 at 42, Mendez's arm 26 cm/f at
// 56 to 1.5 at 58, the dog's 12 cm/f at 44 to 4 at 50).
float KnifeStabFrame(const char* id) {
    if (std::strcmp(id, "melee.free_leon_r_escape_knife") == 0) return 40.0f;
    if (std::strcmp(id, "melee.free_leon_r_escape_knife_mendez") == 0) return 57.0f;
    if (std::strcmp(id, "melee.free_leon_r_escape_knife_dog") == 0) return 48.0f;
    if (std::strcmp(id, "melee.free_leon_r_grab_parry") == 0) return 11.0f;  // the plaga's bite parried: his thrust 10 cm/f at 9 to 4 at 15
    return 1.0e9f;
}

// The frame from which the stolen weapon is in his right hand (before it, from StealFrame, in his left): the second counter's 90.
// The first counter's too (user, 2026-11-11: "he takes it straight in the right hand, but really he takes it in the left and passes it
// to the right"; re6_melee 172 / 173: his left hand on the zombie's weapon hand 30-69, away with it from 72, his hands together 93-96,
// then the right arm's swing 126-128): 94.
// The second counter straight in the right hand at 42 (user, 2026-11-11: "not in the second: it is the first that starts with the left
// then the right").
float StealRightFrame(const char* id) {
    return std::strcmp(id, "melee.free_re6_common_club_counter_1") == 0 ? 94.0f : 0.0f;
}
uint32_t g_stolenBaseJoint = 8;  // the hand the Majini held it with (13: a left-handed Majini, the pair mirrored)
uint32_t g_stolenHand = 0;       // the hand set now

// The Majini's own weapon release (VA 0x85DFB0, thiscall, no argument, ret: its weapon's per-class release - the weapon's vtable +0x1D8
// with the Majini - then its +0x1B6C / +0x1F50 cleared and +0x18DC |= 2; about 20 callers, the arm shot among them).
bool CallMajiniWeaponRelease(uintptr_t majini) {
    __try {
        reinterpret_cast<void(__fastcall*)(void*, void*)>(mem::Rva(0x45DFB0))(reinterpret_cast<void*>(majini), nullptr);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// At the move's end RE6 drops it (user, 2026-11-11: "at the end of the animation the weapon goes back into the enemy's hand; it should
// stay detached so Chris lets it fall to the ground, as when I shoot an enemy's hand and it drops its weapon"; "it works natively for the
// one-handed weapons - clubs, bottles, wrenches, axes - not for the two-handed ones like the long sticks: drop those by hand"). The
// Majini's release (VA 0x85DFB0) clears its pointers, then the weapon's own drop - its action 4 cItAction_it_act_drop (every weapon's
// table: 0 wait, 1 throw, 2 get, 3 put, 4 drop; asked through its vtable +0xDC, VA 0xB59030; a shot's drop detaches it through VA
// 0x489860 SetParent(0, -1) - traced on a bottle) - while it is still drawn in player 1's hand: kept there until the game detached it
// (TickStolenDrop), so it falls from his hand; not detached within 0.5 s, the trainer makes its fall (player.cpp DropStolenWeapon).
bool RequestEnemy(uintptr_t enemy, uint32_t action, uintptr_t other);  // below
struct StolenDrop {
    uintptr_t weapon = 0, majini = 0;
    ULONGLONG since = 0;
    float feet = 0.0f;
};
StolenDrop g_stolenDrop;  // render thread

void EndStolenWeapon() {
    if (!g_stolenFrom) return;
    bool alive = false;
    for (uintptr_t u : actors::Enemies()) alive = alive || u == g_stolenFrom;
    uintptr_t weapon = 0;
    const bool held = alive && mem::Read(g_stolenFrom + 0x1B6C, weapon) && weapon;
    const bool released = held && CallMajiniWeaponRelease(g_stolenFrom);
    const bool asked = released && RequestEnemy(weapon, 4, 0);
    const uintptr_t p = actors::InGame() ? actors::Player(0) : 0;
    float feet = 0.0f;
    if (released && p) mem::Read(p + 0x34, feet);
    LOG("wesker moves: the weapon of %08X %s", static_cast<unsigned>(g_stolenFrom),
        !held ? "no longer held" : !released ? "back to it (its release failed)"
                                 : asked ? "released, its drop asked" : "released, its drop refused");
    if (released) {
        g_stolenDrop = { weapon, g_stolenFrom, GetTickCount64(), feet };  // still drawn in his hand until detached
    } else {
        SetStolenWeapon(0, 0, 0);
    }
    g_stolenHand = 0;
    g_stolenFrom = 0;
}

void TickStolenDrop() {
    StolenDrop& d = g_stolenDrop;
    if (!d.weapon) return;
    bool alive = false;
    for (uintptr_t u : actors::Enemies()) alive = alive || u == d.majini;
    uintptr_t parent = 0;
    if (!alive || !mem::Read(d.weapon + 0x18, parent) || parent != d.majini) {
        if (!g_stolenFrom) SetStolenWeapon(0, 0, 0);
        LOG("wesker moves: the stolen weapon %08X %s", static_cast<unsigned>(d.weapon), alive ? "dropped by the game" : "gone with its Majini");
        d = {};
        return;
    }
    if (GetTickCount64() - d.since < 500) return;
    DropStolenWeapon(d.weapon, d.majini, d.feet);
    if (!g_stolenFrom) SetStolenWeapon(0, 0, 0);
    LOG("wesker moves: the stolen weapon %08X not dropped by the game: its fall made by the trainer", static_cast<unsigned>(d.weapon));
    d = {};
}

bool g_knifeDrawnForMove = false;  // KnifeIntoHand drew it: the weapon in hand before given back at the move's end
DWORD g_restoreCheck = 0;           // the weapon given back then (research: what is in hand after)
uint32_t g_restoreCheckGrid = 0xFF;
bool g_restoreChecked = false;
uint32_t g_knifePreviousGrid = 0xFF;

bool EquipPlayerGrid(uintptr_t p, uint32_t grid) {
    __try {
        reinterpret_cast<void(__fastcall*)(void*, void*, uint32_t)>(mem::Rva(0x84D480))(reinterpret_cast<void*>(p + 0x21A0), nullptr, grid);
        reinterpret_cast<void(__fastcall*)(void*, void*, int, int)>(mem::Rva(0x75A7A0))(reinterpret_cast<void*>(p), nullptr, 0xE, 5);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
    return true;
}

// A knife in hand for the move (user, 2026-11-10: "you drew what was in the sheath instead of the knife I had in hand: he cut the
// throat with a pistol; I can have knives in the inventory"): a knife in hand already is kept (the sheath's or the inventory's); else
// the sheath's (grid 9) if it holds a knife, else one of the grid's (0-8) - never another weapon. The weapon in hand before noted.
// `inventoryToo` false: the sheath's only (the knife parry's riposte). `sheathFirst`: the sheath's knife even if an inventory knife is in
// hand (the knife parry from the sheath's aim: user, 2026-11-18, "the sheath's aim parries only with the sheath's knife").
bool KnifeIntoHand(uintptr_t p, bool inventoryToo = true, bool sheathFirst = false) {
    g_knifeDrawnForMove = false;
    if (IsKnifeItem(PlayerHeldItem(p)) && (!sheathFirst || PlayerHeldGrid(p) == 9)) return true;
    int sheath = -1, inventory = -1;
    g_knifePreviousGrid = 0xFF;
    // The item in hand before (user, 2026-11-19: "after a finisher the first cell, the handgun ammunition, comes out every time", then "with
    // the ammunition in hand, I do want it back in hand"): the grid of the item in hand, whatever it is, else the record marked in use (+0x1C
    // 1) - the flags alone named the first cell once the game had drawn it after a move.
    const uint32_t heldGrid = PlayerHeldGrid(p);
    uint32_t marked = 0xFF;
    for (int k = 0; k < 24; ++k) {
        const uintptr_t record = p + 0x21A4 + 0x30 * k;
        uint32_t id = 0, grid = 0, state = 0;
        uint8_t inUse = 0;
        if (!mem::Read(record + 0x29, inUse) || !inUse || !mem::Read(record + 4, id) || !(id & 0xFFFF) || !mem::Read(record + 0x18, grid) ||
            !mem::Read(record + 0x1C, state))
            continue;
        if (grid <= 8 && grid == heldGrid) g_knifePreviousGrid = grid;
        else if (grid <= 8 && state == 1) marked = grid;
        if (!IsKnifeItem(static_cast<uint16_t>(id & 0xFFFF))) continue;
        if (grid == 9) sheath = 9;
        else if (inventoryToo && grid <= 8 && inventory < 0) inventory = static_cast<int>(grid);
    }
    if (g_knifePreviousGrid == 0xFF) g_knifePreviousGrid = marked;
    const int grid = sheath >= 0 ? sheath : inventory;
    if (grid < 0 || !EquipPlayerGrid(p, static_cast<uint32_t>(grid))) return false;
    g_knifeDrawnForMove = true;
    // The item held before marked as the game marks it when it draws the knife itself (its record +0x1C = 2; the item in hand 1): the
    // game's own knife put-away (action 0x24, where the move ends) draws that one again (user, 2026-11-19: "it goes through the ammunition
    // before the right one, every time" - the equip call left the mark on an older item, the first cell's ammunition). Any other 2 cleared.
    for (int k = 0; k < 24 && g_knifePreviousGrid <= 8; ++k) {
        const uintptr_t record = p + 0x21A4 + 0x30 * k;
        uint32_t id = 0, at = 0, state = 0;
        uint8_t inUse = 0;
        if (!mem::Read(record + 0x29, inUse) || !inUse || !mem::Read(record + 4, id) || !(id & 0xFFFF) || !mem::Read(record + 0x18, at) ||
            !mem::Read(record + 0x1C, state) || state == 1)
            continue;
        if (at == g_knifePreviousGrid && state != 2) mem::Write<uint32_t>(record + 0x1C, 2);
        else if (at != g_knifePreviousGrid && state == 2) mem::Write<uint32_t>(record + 0x1C, 0);
    }
    LOG("wesker moves: the knife of cell %d in hand for the knife move (the weapon of cell %u before)", grid, g_knifePreviousGrid);
    return true;
}

// The guard (em80 0x74, 123 frames, 2 s) froze Chris far too long (user, 2026-10-23). Its layer speed P+0x3A4 is set
// back to 1 by the game every frame (recorded: 2.0 written at its start, 1.0 the next frame), so player 1's unit time
// scale +0xFD4 (1.0 from the uWork constructor, only read afterwards; enemies.cpp, licker.cpp) is doubled while the
// guard plays, then given back.
std::atomic<float> g_guardSpeed{ 2.0f };  // "Vitesse de la garde de Wesker (parade)" (x2 without the option)
uintptr_t g_guardSped = 0;  // render thread
float g_guardSavedScale = 1.0f;

void SpeedGuard(uintptr_t p, bool on) {
    if (!on) {
        if (g_guardSped && g_guardSped == p) mem::Write(g_guardSped + 0xFD4, g_guardSavedScale);
        g_guardSped = 0;
        return;
    }
    const float factor = g_guardSpeed.load(std::memory_order_relaxed);
    if (g_guardSped == p) {
        mem::Write(p + 0xFD4, g_guardSavedScale * factor);  // the slider may move meanwhile
        return;
    }
    float scale = 1.0f;
    if (!mem::Read(p + 0xFD4, scale) || scale < 0.5f || scale > 2.0f) return;  // not the plain 1.0 expected
    g_guardSped = p;
    g_guardSavedScale = scale;
    mem::Write(p + 0xFD4, scale * factor);
    LOG("wesker moves: guard played x%.1f (time scale %.2f)", factor, scale * factor);
}

// Chris's counter on Wesker steps him back about 1.2 m (made for Wesker's synchronised reaction; recorded 2026-10-23:
// with the Majini's own recoil they ended 4.7 m apart). The user kept the parried state at once and wanted Chris to stay
// put: his ground position is held where the counter started while it plays (height left to the game).
uintptr_t g_counterHeld = 0;  // render thread
// The RE6 parry's counters (user, 2026-11-01: "Chris's counter, and Sheva's: she counters Wesker in the fight too"). The
// players' events of the Wesker fights, em80_pl, hold Chris's motions at 0x00-0x19 and Sheva's at 0x64-0x7D in the same
// order (her own motions, most of the same lengths): his counter 0x01 (176 frames), hers 0x65 (121 frames). Their blow:
// his punch at frame 66 (measured from his hands' reach, 2026-10-23: the right hand thrown forward 80 cm in frames 60-68,
// at head height). The blow lands at the striking limb's contact (TickCounterBlow, user 2026-11-01: "the enemy reacts
// before the contact"; any limb from the swing hit at once: his left forearm at frame 56, her right forearm at 50, the
// target held close). Measured offline on Chris's skeleton (scratchpad counter_limbs.py, em80_pl): his right wrist
// thrown forward from 60 to 68 at 140 cm (fastest 64-66); hers sweeps the right leg low at 52-54, then her left leg
// kicks high, the ankle 125-155 cm up and 93 cm ahead at frames 72-76 (her blow; the sound event 70 at 73). `punch`:
// the slide's end and the blow on an enemy without hurt shapes.
struct CounterMove {
    uint16_t index;   // em80_pl
    float punch;      // the blow's frame
    float from, to;   // the blow's window: the striking limb's contact with the target
    uint32_t parts;   // that limb (kLimbParts below: 0 / 1 right forearm / fist, 6 / 7 left shin / foot)
};
constexpr CounterMove kCounters[] = { { 0x01, 66.0f, 60.0f, 76.0f, 0x03 }, { 0x65, 74.0f, 68.0f, 86.0f, 0xC0 } };
std::atomic<int> g_counterVariant{ 0 };  // the counter playing (kCounters)
// Their lines in the free melee tables (Chris's and Sheva's tabs: "Contre RE6").
const char* const kCounterIds[2] = { "melee.free_chris_counter", "melee.free_sheva_counter" };
uint32_t CounterMotion(int variant) {
    return (static_cast<uint32_t>(kWeskerPlayerBank) << 8) | kCounters[variant < 0 || variant > 1 ? 0 : variant].index;
}
float CounterPunchFrame() { return kCounters[g_counterVariant.load(std::memory_order_relaxed) == 1 ? 1 : 0].punch; }

// The motion carries his body away from his origin (hip joint 1.2 m off it 5 frames in), back over the motion, and
// from frame ~155 the origin's own root motion catches up with the body (recorded: hip 67 cm off at 155, 8 at 170).
// Holding the origin left that step back in (user, 2026-10-23: "Chris still steps back, his punch never reaches the
// Majini") and made him slide back to it at the end: his hip (joint 0) is held instead, over the whole counter, from the
// spot he stood on, slid to the punch's reach of its target until the punch (the target followed), then left there.
// 70 cm: the fist went through it (user, 2026-10-23: 5 cm more, "almost right").
constexpr float kCounterReach = 75.0f;        // cm from his hip to the target's origin at the punch
constexpr float kCounterSlideFrames = 45.0f;  // the slide over, before the punch is thrown (frames 60-68)
constexpr float kCounterMaxSlide = 250.0f;
float g_counterStart[2] = {}, g_counterHold[2] = {}, g_counterDir[2] = {};
bool g_counterSlide = false;

bool ReadHip(uintptr_t p, float (&hip)[3]) {
    uintptr_t joints = 0;
    return mem::Read(p + 0x318, joints) && joints && mem::SafeRead(reinterpret_cast<void*>(joints + 0x80), hip, sizeof(hip));
}

void HoldCounterSpot(uintptr_t p, bool on, float frame, uintptr_t target) {
    if (!on) {
        g_counterHeld = 0;
        return;
    }
    float pos[3]{}, hip[3]{}, at[3]{};
    if (!mem::SafeRead(reinterpret_cast<void*>(p + 0x30), pos, sizeof(pos)) || !ReadHip(p, hip)) return;
    const bool targetAt = target && mem::SafeRead(reinterpret_cast<void*>(target + 0x30), at, sizeof(at));
    if (g_counterHeld != p) {
        // His hip stood over his origin before the counter (the motion's offset may already be in this frame's pose).
        g_counterHeld = p;
        g_counterStart[0] = g_counterHold[0] = pos[0];
        g_counterStart[1] = g_counterHold[1] = pos[2];
        const float dx = at[0] - pos[0], dz = at[2] - pos[2], length = std::sqrt(dx * dx + dz * dz);
        g_counterSlide = targetAt && length > 1.0f && length < kCounterReach + kCounterMaxSlide;
        if (g_counterSlide) g_counterDir[0] = dx / length, g_counterDir[1] = dz / length;
        LOG("wesker moves: counter from %.0f cm of its target, slid to %.0f", targetAt ? length : -1.0f,
            g_counterSlide ? kCounterReach : -1.0f);
    }
    if (g_counterSlide && targetAt && frame <= CounterPunchFrame()) {
        const float goal[2] = { at[0] - g_counterDir[0] * kCounterReach, at[2] - g_counterDir[1] * kCounterReach };
        float s = frame / kCounterSlideFrames;
        s = s < 0.0f ? 0.0f : s > 1.0f ? 1.0f : s;
        s = s * s * (3.0f - 2.0f * s);
        g_counterHold[0] = g_counterStart[0] + (goal[0] - g_counterStart[0]) * s;
        g_counterHold[1] = g_counterStart[1] + (goal[1] - g_counterStart[1]) * s;
    }
    pos[0] += g_counterHold[0] - hip[0];
    pos[2] += g_counterHold[1] - hip[2];
    mem::SafeWrite(reinterpret_cast<void*>(p + 0x30), pos, sizeof(pos));
}

// The punch's reach, logged when it lands (kCounterReach to tune): the right hand (joint 8) ahead of the hip.
void LogCounterReach(uintptr_t p, uintptr_t target) {
    uintptr_t joints = 0;
    float hip[3]{}, hand[3]{}, at[3]{}, origin[3]{};
    if (!ReadHip(p, hip) || !mem::Read(p + 0x318, joints) ||
        !mem::SafeRead(reinterpret_cast<void*>(p + 0x30), origin, sizeof(origin)) ||
        !mem::SafeRead(reinterpret_cast<void*>(joints + 8 * 0x90 + 0x80), hand, sizeof(hand)) || !target ||
        !mem::SafeRead(reinterpret_cast<void*>(target + 0x30), at, sizeof(at)))
        return;
    const float ahead = (hand[0] - hip[0]) * g_counterDir[0] + (hand[2] - hip[2]) * g_counterDir[1];
    const float hipToTarget = (at[0] - hip[0]) * g_counterDir[0] + (at[2] - hip[2]) * g_counterDir[1];
    const float originAhead = (origin[0] - hip[0]) * g_counterDir[0] + (origin[2] - hip[2]) * g_counterDir[1];
    LOG("wesker moves: counter punch, hand %.0f cm ahead of the hip (height %.0f), target %.0f cm ahead (height %.0f), "
        "origin %.0f cm ahead", ahead, hand[1] - at[1], hipToTarget, hip[1] - at[1], originAhead);
}

// A free melee move asked from elsewhere (RequestCombatMove: the front escape follow-up, the melee swaps), started at
// the next render frame on its target (0 = as its key does).
std::atomic<int> g_moveRequest{ -1 };
std::atomic<bool> g_moveRequestChained{ false };  // a parry's riposte: started chained (no stamina cost, from any action)
// The request pays its stamina once it starts (the weapon steal: user, 2026-11-12, "pressing attack while locked in a counter takes the
// stamina as if I had attacked" - logged: the steal asked by the prompt during the perfect parry, paid, then refused).
std::atomic<bool> g_moveRequestSpend{ false };
bool g_spendThisStart = false;  // render thread: the request's start pays (StartCombatMove)
// CutMoveForParry (parry.cpp, game thread): the tick of the cut, the cut move's start (TickParryCut drops only that one), asked.
std::atomic<DWORD> g_parryCut{ 0 }, g_parryCutStart{ 0 };
std::atomic<bool> g_parryCutAsked{ false };
// Every parry's tick (CutMoveForParry, a move cut or not): the RE6 melee's press still waiting is dropped then (user, 2026-11-12: "often the
// counter is validated - its sound and ring - but Chris just does a series blow: once the counter is validated the other moves must be
// refused and the counter played"; logged: the parry came first, nothing to cut, then the series from the same press started 30 ms
// after it in the same frame as the counter's request, which failed on it).
std::atomic<DWORD> g_parryAt{ 0 };
// A move started from a game prompt (MarkNativeTrigger: the melee swaps, their weapon steal, the swap's throw): the table's "Sans
// invincibilité (natif)" box decides for it (StartCombatMove, within 400 ms, used once).
std::atomic<DWORD> g_nativeTriggerTick{ 0 };
std::atomic<uintptr_t> g_moveRequestTarget{ 0 };
std::atomic<DWORD> g_moveRequestTick{ 0 };
// The throw parry's riposte (parry.cpp, game thread): its enemy, thrown at the next render frame (TickCombat).
std::atomic<uintptr_t> g_throwRiposte{ 0 };
std::atomic<uintptr_t> g_escapeThrow{ 0 };  // the back escape's Majini, thrown once player 1 is out of the hold (RequestEscapeThrow)
// "Désaisie façon RE4 (Leon)" (user, 2026-11-12: "Leon RE4's front escape, with the Majini as the victim, in place of the escape from an
// enemy"): a Majini's push-off NeckHangDmg 0x9A refused while it holds player 1 (NeckHang 0x99, he in his hold's event), and Leon's
// escape played on it at the next render frame from the hold; if it cannot start, its push-off given back (never left held).
std::atomic<bool> g_re4FrontEscape{ true };
std::atomic<uintptr_t> g_frontEscape{ 0 };
std::atomic<DWORD> g_frontEscapeTick{ 0 };
std::atomic<bool> g_letFrontEscape{ false };  // the push-off asked by the trainer itself (the fallback)
// "Désaisie de dos façon RE4 Remake (Leon)" (user, 2026-11-13: "the back escape with its victim, to replace the beta back throw"): 0 the
// game's, 1 version A, 2 version B, 3 either at random. A Majini's fall out of its back hold (BackHoldDmg 0x9C asked from BackHold 0x9B
// while player 1 is in his hold's event) lets the game's escape start, and Leon's escape (its Majini side) is asked over it 40 ms later
// (TickCombat), as the front one.
std::atomic<int> g_re4rBackEscape{ 1 };
std::atomic<uintptr_t> g_backEscape{ 0 };
std::atomic<DWORD> g_backEscapeTick{ 0 };
// "Désaisie au couteau" (licker.cpp): Leon's knife escape (RE4 Remake) asked once the game let player 1 go (its struggle won, a trainer
// hold's escape asked): played over his own release 40 ms later, as the RE4 front escape over the push-off; asked again each frame for
// 1.5 s if refused. Turned to the grabber's hips (a back hold's origin is his own), else its origin, else straight ahead.
std::atomic<bool> g_knifeEscapeOption{ true };
std::atomic<bool> g_knifeEscapePending{ false };
std::atomic<uintptr_t> g_knifeEscapeHolder{ 0 };
std::atomic<DWORD> g_knifeEscapeTick{ 0 };
bool g_knifeEscapeFailed = false;  // render thread: its first refusal logged
// Its push-off let through, the pair asked over it (user, 2026-11-12, the tries logged: refused and the pair asked at once, the Majini
// leaving its hold ended his event 7 ms later and the game's idle came over Leon's motion; refused, the Majini let go with its Wait,
// he stayed 2 s in his push-off F6F): once the Majini is in its push-off (40 ms) the pair is asked while he plays his own push-off - a
// request taken there, as "Coup après une désaisie de face"'s.
// The point player 1 faces at a move's start instead of its target's origin (the back escape's throw: the holder's origin is his own).
bool g_faceOverride = false;
float g_facePoint[3]{};
std::atomic<DWORD> g_escapeThrowTick{ 0 };
std::atomic<DWORD> g_throwRiposteTick{ 0 };
std::atomic<bool> g_throwNearest{ false };  // a melee swap's throw without a target: the nearest enemy
enum class Reaction { BlowOff, KnockDown, ReculLeg, Thrown, Slide, Recoil, Ground, Re6Light, Re6Strong, Re6Elbow, Re6Sprint, Re6Tired,
                      Re6Counter, Re6Trip };
struct CombatMove {
    const char* id;
    const char* name;
    int bank;
    uint16_t index;
    int damage;
    Reaction reaction;
    float from, to;  // the hit window, as parts of the motion (none: from > to)
    bool behind = false;  // a kick behind him (user: his back turned to the enemy, the hits behind)
    // Turned to the nearest enemy at the start (user, 2026-10-23: the back kick turns him round like a quick turn and the
    // final kick series must go straight ahead: played where he faces, the hits from his facing at the start).
    bool lock = true;
    float from2 = 1.0f, to2 = 0.0f;  // a second hit window, each enemy hit again in it (the kick series' spin)
    // The move ends there (idle asked), as a part of the motion (user, 2026-10-25: Jill's sweep ends in her own pose).
    float end = 1.0f;
    // It starts at this frame of its motion (user, 2026-10-28: Jill's dodge in place is her guard pose, the end of her
    // kick that the kick cuts): MoveBeginStart.
    float begin = 0.0f;
    // An RE4 pair (user, 2026-10-31: the suplex and the neck break "in the void"): the Majini's side, slot of
    // re4_pairs_shared_origin.lmt (PairVictimMotion), played from player 1's origin and yaw as Jill's throw plays its own.
    int victim = -1;
};
// Wesker's dodges (DmgNot motions, user 2026-10-23: in the free melee and the melee swaps): no hit, invulnerable. Named by
// their direction (user, 2026-10-28: 1 left, 2 right, 3 back, 4 forward, 6 low; the "Dodge Wesker" style).
constexpr CombatMove kCombat[] = {
    { "melee.free_wesker_kick1", "Coup de pied de Wesker 1", kWeskerBank, 0xC8, 300, Reaction::BlowOff, 0.25f, 0.60f },
    { "melee.free_wesker_kick2", "Coup de pied de Wesker 2", kWeskerBank, 0xC9, 300, Reaction::BlowOff, 0.25f, 0.60f },
    // Windows measured from the foot's height on Chris's skeleton (tools/motion_preview.py, 2026-10-23; user: the back
    // kick hit at its start, the series' spin never hit): back kick foot up 0.43-0.66 (peak 0.51-0.58); series first
    // kick 0.18-0.39, its spin 0.53-0.71.
    { "melee.free_wesker_kick3", "Coup de pied retourné de Wesker", kWeskerBank, 0xCA, 300, Reaction::BlowOff, 0.47f, 0.63f,
      true, false },
    { "melee.free_wesker_sweep", "Balayage de Wesker", kWeskerBank, 0xDE, 200, Reaction::KnockDown, 0.20f, 0.60f },
    { "melee.free_wesker_riposte", "Série de coups de pied de Wesker (fin d'esquives)", kWeskerBank, 0x2C, 400,
      Reaction::BlowOff, 0.20f, 0.38f, false, false, 0.54f, 0.70f },
    { "melee.free_jill_throw", "Projection de Chris", kJillBank, 0x01, 400, Reaction::Thrown, 0.75f, 0.95f },
    { "melee.free_wesker_dodge1", "Esquive gauche de Wesker (em80 0x14)", kWeskerBank, 0x14, 0, Reaction::BlowOff, 1.0f, 0.0f,
      false, false },
    { "melee.free_wesker_dodge2", "Esquive droite de Wesker (em80 0x13)", kWeskerBank, 0x13, 0, Reaction::BlowOff, 1.0f, 0.0f,
      false, false },
    { "melee.free_wesker_dodge3", "Esquive arrière de Wesker (em80 0x18)", kWeskerBank, 0x18, 0, Reaction::BlowOff, 1.0f, 0.0f,
      false, false },
    { "melee.free_wesker_dodge4", "Esquive avant de Wesker (em80 0x19)", kWeskerBank, 0x19, 0, Reaction::BlowOff, 1.0f, 0.0f,
      false, false },
    { "melee.free_wesker_dodge5", "Esquive de Wesker 5 (em80 0x26)", kWeskerBank, 0x26, 0, Reaction::BlowOff, 1.0f, 0.0f,
      false, false },
    { "melee.free_wesker_dodge6", "Esquive basse de Wesker (em80 0x17)", kWeskerBank, 0x17, 0, Reaction::BlowOff, 1.0f, 0.0f,
      false, false },
    // Jill's, second part of her fight (user, 2026-10-25; at the end, the order above being the melee swaps' and the
    // combos'): her throw (the Majini plays Chris's side of it), her high kick (Wesker's kicks' damage), her cartwheels and
    // round-off (no hit, invulnerable). Hit windows to adjust.
    // Her throw is two moves (user, 2026-10-25: "she leaps forward in a somersault and, touching someone at its end, the
    // catch starts"): AtckCatch's leap em84atk 0x3E (169 frames), then on an enemy reached the catch 0x3C (kThrow2Catch).
    // A miss is cut before her landing pose (user). Her native catch, sampled 2026-10-25: started at frame 36 of 169 with
    // Chris 131 cm away, he put at her very position turned the other way, neither moving after (the motions do it all).
    { "melee.free_jill2_throw", "Projection de Jill (2e phase)", kJill2AtkBank, 0x3E, 0, Reaction::BlowOff, 1.0f, 0.0f, false,
      true, 1.0f, 0.0f, 0.55f },
    // Cut before her guard at its end (user, 2026-10-26): em84atk 0x33, 122 frames: the kick 15-40, landed 55, upright
    // 78, then crouched in her guard to the end (tools/motion_preview.py).
    { "melee.free_jill2_kick", "Coup de pied de Jill", kJill2AtkBank, 0x33, 300, Reaction::BlowOff, 0.25f, 0.55f, false, true,
      1.0f, 0.0f, 0.65f },
    { "melee.free_jill2_cartwheel1", "Roue de Jill 1", kJill2NmlBank, 0x1E, 0, Reaction::BlowOff, 1.0f, 0.0f, false, false },
    { "melee.free_jill2_cartwheel2", "Roue de Jill 2", kJill2NmlBank, 0x1F, 0, Reaction::BlowOff, 1.0f, 0.0f, false, false },
    // Her round-off somersault: em84atk 0x06 (112 frames; the move test's slot 24, user; 0x0B was her drawing both pistols).
    // Cut before she aims at its end (user).
    { "melee.free_jill2_roundoff", "Rondade de Jill", kJill2AtkBank, 0x06, 0, Reaction::BlowOff, 1.0f, 0.0f, false, false, 1.0f,
      0.0f, 0.70f },
    // Her back flip: em84nml 0x20 (56 frames; the move test's slot 19, user).
    { "melee.free_jill2_backflip", "Flip arrière de Jill", kJill2NmlBank, 0x20, 0, Reaction::BlowOff, 1.0f, 0.0f, false, false,
      1.0f, 0.0f, 0.70f },  // cut before her pose at its end (user)
    // Her forward sweep: em84atk 0x34 (91 frames; the move test's slot 28, user), knocking down as Wesker's, cut before her
    // own pose at its end.
    { "melee.free_jill2_sweep", "Balayage de Jill", kJill2AtkBank, 0x34, 200, Reaction::KnockDown, 0.20f, 0.55f, false, true,
      1.0f, 0.0f, 0.65f },
    // Her slide (AtckSliding): em84atk 0x35 (156 frames; the move test's slot 29, user), knocking down. Window to adjust.
    // Cut before her pose at its end, after his getup (user: 70 % cut a hair too much, the getup must end). Played where
    // he faces, no enemy aimed at (user, 2026-10-30: "just in the character's direction").
    { "melee.free_jill2_slide", "Glissade de Jill", kJill2AtkBank, 0x35, 200, Reaction::KnockDown, 0.15f, 0.50f, false, false,
      1.0f, 0.0f, 0.78f },
    // Her throw's catch (not an option of its own: started by the leap on the enemy it reaches).
    // Cut before her pose at its end, as the missed leap (user); its hit before the cut.
    { "melee.free_jill2_catch", "Projection de Jill (2e phase), prise", kJill2AtkBank, 0x3C, 400, Reaction::Thrown, 0.45f, 0.70f,
      false, true, 1.0f, 0.0f, 0.72f },
    // Her somersault kick of the first part (AtckKick 0x12, em83act 0x00, 152 frames; user, 2026-10-27). On Chris's
    // skeleton (tools/motion_preview.py pose): run-up to 20, upside down 28-52, the feet coming down 75-90 cm ahead of the
    // hips 44-56 (the kick), landed 60 after about 2.5 m, sliding up, her guard from about 0.78: hit 0.26-0.38, cut there.
    { "melee.free_jill1_salto", "Salto de Jill (coup de pied)", kJill1ActBank, 0x00, 300, Reaction::BlowOff, 0.26f, 0.38f,
      false, true, 1.0f, 0.0f, 0.76f },
    // Leon's (user, 2026-10-28), at the end (the indices above are the melee swaps' and the combos'). RE4 (2005): the
    // strikes' windows around the frame where the limb is furthest out (research\re4_anims\REPORT.md section 6: 60 fps
    // frames of 51 / 101 / 97 / 131 / 103), the knife's a stagger with a prompt (the parried state "Recul + Leg"); the
    // paired moves (suplex, neck break, grab escapes) played alone to see them ("test").
    { "melee.free_leon_slash", "Coup de couteau de Leon (RE4)", kRe4LeonBank, 0x02, 60, Reaction::ReculLeg, 0.18f, 0.35f },
    { "melee.free_leon_slash_low", "Coup de couteau bas de Leon (RE4)", kRe4LeonBank, 0x04, 60, Reaction::ReculLeg, 0.28f,
      0.45f },
    { "melee.free_leon_slash_up", "Coup de couteau haut de Leon (RE4)", kRe4LeonBank, 0x06, 60, Reaction::ReculLeg, 0.22f,
      0.40f },
    { "melee.free_leon_roundhouse", "Coup de pied circulaire de Leon (RE4)", kRe4LeonBank, 0x08, 300, Reaction::BlowOff,
      0.30f, 0.45f },
    { "melee.free_leon_kick_kneeling", "Coup de pied de Leon sur un ennemi à genoux (RE4)", kRe4LeonBank, 0x09, 300,
      Reaction::BlowOff, 0.26f, 0.40f },
    // Wesker's palm strike of RE4's Mercenaries (plem10Showtay plays this entry: shotei, the palm heel; the agent's
    // REPORT section 6) in his tab, HUNK's neck break in his own (user, 2026-10-28: "one sub-tab per character").
    { "melee.free_wesker4_palm", "Coup de paume de Wesker (RE4)", kRe4LeonBank, 0x0A, 300, Reaction::BlowOff, 0.19f, 0.30f },
    { "melee.free_leon_front_kick", "Coup de pied haut de Leon (RE4)", kRe4LeonBank, 0x0D, 300, Reaction::BlowOff, 0.22f,
      0.35f },
    // With an enemy's side (RE4's pairs, user 2026-10-31): its damage when its head hits the ground / when its neck turns
    // (scratchpad pair_timing.py on the victims: the head on the ground at frame 45 of 177 - the first window, 0.40, made
    // the head blow late, user; the head turning 180 degrees from the chest over frames 74-116 of 155, fastest at 85).
    // Suplex 600 (user's default).
    { "melee.free_leon_suplex", "Suplex de Leon (RE4)", kRe4LeonBank, 0x0B, 600, Reaction::KnockDown, 0.25f, 0.40f, false,
      true, 1.0f, 0.0f, 1.0f, 0.0f, 0 },
    { "melee.free_hunk_neck_break", "Brise-nuque de HUNK (RE4)", kRe4LeonBank, 0x0C, 400, Reaction::KnockDown, 0.52f, 0.65f,
      false, true, 1.0f, 0.0f, 1.0f, 0.0f, 2 },
    // Leon's front escape with the Majini's side (user, 2026-11-12: "make the Majini play the victim's part"): the RE4 pair kick-off,
    // re4_pairs_shared_origin.lmt 6 (the Ganado's em10:654 with Leon's em10:661, this motion; the Majini 47 cm in front, facing him).
    { "melee.free_leon_escape_front", "Libération de face de Leon (RE4)", kRe4LeonBank, 0x12, 100,
      Reaction::KnockDown, 0.28f, 0.40f, false, true, 1.0f, 0.0f, 1.0f, 0.0f, 6 },
    { "melee.free_leon_escape_back", "Libération de dos de Leon, seule (RE4, test)", kRe4LeonBank, 0x14, 100,
      Reaction::KnockDown, 0.30f, 0.50f },
    // His dodges: the side dive cut after the dive (frames 0-60 of 219, then a crouched pose), the back handspring (the
    // knife block, Krauser's hold in fact, and the quick turn dropped: user, 2026-10-28).
    { "melee.free_leon_dodge_dive", "Plongeon latéral de Leon (RE4)", kRe4LeonBank, 0x0E, 0, Reaction::BlowOff, 1.0f, 0.0f,
      false, false, 1.0f, 0.0f, 0.30f },
    // The back handspring cut after its first bounce (frame 70 of 147: landed at 44, a hop to 70, another to 96, then he
    // stands; user, 2026-10-28: "l'attente en fin est trop longue", then 2026-10-29: the aim window after a perfect
    // dodge closed before it ended, "arrête l'anim après le premier rebond").
    { "melee.free_leon_dodge_handspring", "Saut arrière de Leon (RE4)", kRe4LeonBank, 0x0F, 0, Reaction::BlowOff, 1.0f, 0.0f,
      false, false, 1.0f, 0.0f, 0.48f },
    // RE4 Remake: his knife parries (the parry slots 0-5) and the kicks that follow a parry (10-12, a 2.5-3.3 m run-up to
    // the stunned enemy: windows to adjust), his knife grab moves alone (their enemy side not played yet: "test").
    { "melee.free_leon_r_parry", "Parade au couteau de Leon (RE4 Remake, test)", kRe4rParryBank, 0, 0, Reaction::BlowOff,
      1.0f, 0.0f },
    // The knife parry's riposte (user, 2026-11-12, in place of the game's attack_knife_flying 0x3E): its base damage 100 for the table's
    // damage column, given by the parry to a bare-handed attacker only (PerfectParryDamage); no hit window of its own.
    { "melee.free_leon_r_parry_just", "Parade parfaite de Leon (RE4 Remake, test)", kRe4rParryBank, 1, 100, Reaction::BlowOff,
      1.0f, 0.0f },
    { "melee.free_leon_r_parry_draw", "Parade de Leon, couteau dégainé (RE4 Remake, test)", kRe4rParryBank, 2, 0,
      Reaction::BlowOff, 1.0f, 0.0f },
    { "melee.free_leon_r_parry_left", "Parade de Leon à gauche (RE4 Remake, test)", kRe4rParryBank, 3, 0, Reaction::BlowOff,
      1.0f, 0.0f },
    { "melee.free_leon_r_parry_right", "Parade de Leon à droite (RE4 Remake, test)", kRe4rParryBank, 4, 0, Reaction::BlowOff,
      1.0f, 0.0f },
    { "melee.free_leon_r_parry_lose", "Parade ratée de Leon (RE4 Remake, test)", kRe4rParryBank, 5, 0, Reaction::BlowOff,
      1.0f, 0.0f },
    { "melee.free_leon_r_kick_a", "Coup de pied de Leon après la parade A (RE4 Remake)", kRe4rParryBank, 10, 300,
      Reaction::BlowOff, 0.45f, 0.70f },
    { "melee.free_leon_r_kick_b", "Coup de pied de Leon après la parade B (RE4 Remake)", kRe4rParryBank, 11, 300,
      Reaction::BlowOff, 0.45f, 0.70f },
    { "melee.free_leon_r_kick_c", "Coup de pied de Leon après la parade C (RE4 Remake)", kRe4rParryBank, 12, 300,
      Reaction::BlowOff, 0.45f, 0.70f },
    // Ended at 0.65 (user, 2026-11-12: "at the end Chris stays frozen, the animation is too long: cut the wait at the end"): his joints
    // turn less than 0.7 degrees a frame from frame 200 of 306 (scratchpad escape_end.py), a still pose to the end. The Majini's side
    // (user, 2026-11-12: "the Majini plays its release but not the victim of RE4 Remake's knife"): the Ganado's chc0_grapple 0021
    // (re4_pairs_shared_origin.lmt 14, tools/re4r_pair_victim.py), on Majini only (the dogs and the Executioner will get their own moves).
    { "melee.free_leon_r_escape_knife", "Libération au couteau de Leon (RE4 Remake)", kRe4rGrabBank, 0, 0,
      Reaction::BlowOff, 1.0f, 0.0f, false, true, 1.0f, 0.0f, 0.65f, 0.0f, 14 },
    { "melee.free_leon_r_escape_kill", "Libération au couteau mortelle de Leon, seule (RE4 Remake, test)", kRe4rGrabBank, 1,
      0, Reaction::BlowOff, 1.0f, 0.0f },
    { "melee.free_leon_r_grab_parry", "Saisie parée par Leon, seule (RE4 Remake, test)", kRe4rGrabBank, 2, 0,
      Reaction::BlowOff, 1.0f, 0.0f },
    { "melee.free_leon_r_grab_parry_b", "Saisie parée par Leon B, seule (RE4 Remake, test)", kRe4rGrabBank, 3, 0,
      Reaction::BlowOff, 1.0f, 0.0f },
    { "melee.free_leon_r_knife_kill", "Mise à mort au couteau de Leon, seule (RE4 Remake, test)", kRe4rGrabBank, 4, 0,
      Reaction::BlowOff, 1.0f, 0.0f },
    { "melee.free_leon_r_stealth_kill", "Exécution furtive de Leon, seule (RE4 Remake, test)", kRe4rGrabBank, 5, 0,
      Reaction::BlowOff, 1.0f, 0.0f },
    { "melee.free_leon_r_kneel_finisher", "Achèvement au couteau d'un ennemi à genoux, seul (RE4 Remake, test)",
      kRe4rGrabBank, 6, 0, Reaction::BlowOff, 1.0f, 0.0f },
    { "melee.free_leon_r_escape", "Libération de Leon sans couteau, seule (RE4 Remake, test)", kRe4rGrabBank, 7, 0,
      Reaction::BlowOff, 1.0f, 0.0f },
    // His suplex with its victim (user, 2026-11-12: "it selects nobody: link its victim"): the Ganado's chc0_grapple 1200_Leon_backdrop
    // (re4_pairs_shared_origin.lmt 16, tools/re4r_pair_victim.py; 88 cm ahead of him, its back to him, thrown over him: its hips 132 cm up
    // at frame 55, on the floor behind him at 75 of 187, then it rolls on to its belly 2.5 m behind). Its blow at the landing (0.36-0.42),
    // 600 as the RE4 one.
    { "melee.free_leon_r_suplex", "Suplex de Leon (RE4 Remake)", kRe4rGrabBank, 8, 600, Reaction::KnockDown, 0.36f, 0.42f, false,
      true, 1.0f, 0.0f, 1.0f, 0.0f, 16 },
    // Jill's guard pose, the "Dodge Jill" style's dodge in place (user, 2026-10-28: "la pose que Jill faisait en fin de
    // chacune de ses anims"): her kick em84atk 0x33 from its cut (frame 79 of 122: upright, then crouched in her guard
    // to the end, 46 cm back).
    { "melee.free_jill2_guard_pose", "Pose de garde de Jill", kJill2AtkBank, 0x33, 0, Reaction::BlowOff, 1.0f, 0.0f, false,
      false, 1.0f, 0.0f, 1.0f, 79.0f },
    // The duo moves of Mercenaries Reunion (kPlayerLists; user, 2026-11-05): played alone, each in its character's sub-tab -
    // Chris's TAG NECK first in Wesker's ("a move of Wesker's", user), in Chris's since 2026-11-06 (it is his second duo
    // move: Wesker has none; the id melee.free_wesker_tag_neck had no shortcut bound). Windows from the hands and feet on Chris's skeleton
    // (scratchpad limbs.py, 2026-11-05): Chris's TAG UPPER 0x16 (159 frames) his right uppercut 49-57, then the arm held
    // up; his TAG NECK 0x17 (110) the left hand raised forward 21-30, the right palm 39-47 (the blow); Sheva's TAG ADD 0x16
    // (130) a chop 5-12, an uppercut 24-33, a low left 54-61, an uppercut 66-74 (two windows); Josh's TAG STRAIGHT 0x16
    // (120) a left jab 24-31 and the right straight 33-40, lunging 1 m; Excella's TAG HOOK 0x16 (80) both hands 26-32;
    // Barry's TAG HOOK 0x0A (116) both hands 43-50; Rebecca's TAG HOOK 0x16 (156) both hands raised 3-9 then pushed
    // forward slowly to 48 and held: her fire spray (its melee entry +0x5C = 3 as her FIRE SPRAY's; the flame comes from
    // the game's attack code, not from the motion: not shown by the trainer move yet). The melee swap's choices (swaps.cpp kActions) name them by
    // their index here, 54-60: keep them in this order, before Josh's counter (the last).
    { "melee.free_chris_tag_upper", "Coup duo de Chris (TAG UPPER, Reunion)", kChrisListBank, 0x16, 300, Reaction::BlowOff,
      0.30f, 0.37f },
    { "melee.free_chris_tag_neck", "Coup duo de Chris (TAG NECK, Reunion)", kChrisListBank, 0x17, 300, Reaction::BlowOff,
      0.33f, 0.44f },
    { "melee.free_sheva_tag_add", "Coup duo de Sheva (TAG ADD, Reunion)", kShevaListBank, 0x16, 300, Reaction::BlowOff, 0.03f,
      0.26f, false, true, 0.40f, 0.58f },
    { "melee.free_josh_tag_straight", "Coup duo de Josh (TAG STRAIGHT, Reunion)", kJoshListBank, 0x16, 300,
      Reaction::BlowOff, 0.19f, 0.35f },
    { "melee.free_excella_tag_hook", "Coup duo d'Excella (TAG HOOK, Reunion)", kExcellaListBank, 0x16, 300,
      Reaction::BlowOff, 0.31f, 0.42f },
    { "melee.free_barry_tag_hook", "Coup duo de Barry (TAG HOOK, Reunion)", kBarryListBank, 0x0A, 300, Reaction::BlowOff,
      0.36f, 0.45f },
    // Rebecca's: from her arms stretched out with the spray's sound (user, 2026-11-06: "hit while she prepares her spray,
    // it should be when she stretches her arms"), frames 39-70.
    { "melee.free_rebecca_tag_hook", "Coup duo de Rebecca (TAG HOOK, Reunion)", kRebeccaListBank, 0x16, 300,
      Reaction::BlowOff, 0.25f, 0.45f },
    // "Josh Contre" (user, 2026-11-01: "synchronised as the projection, but the death only from the damage, the critical
    // or the one-hit kill"): Josh's Finisher Front HEAD CRUSH (his row 4 move 5: his side slot 0x0F, the victim's 0x1D,
    // both 145 frames; no attack shape, its param 0xA2 power 3000 - the game's finisher kills and blows the head itself)
    // as a pair: the victim's side from player 1's origin turned to him (its body 1.3 m ahead, lying on its back at the
    // end), the blow when its body is slammed down (its hips from 120 cm at frame 53 to 40 at 60; Josh's effort 10 at 56).
    { "melee.free_josh_counter", "Projection de Josh (Finisher Front)", kJoshActBank, 0x0F, 3000, Reaction::KnockDown, 0.36f,
      0.43f, false, true, 1.0f, 0.0f, 1.0f, 0.0f, kJoshPairVictim + 0x1D },
    // RE6's dodges, slide and getups (user, 2026-11-08; re6_evade.lmt): cut just before their end, the getup then chosen by
    // Re6EvadeEnded. Index order matters there: dodges first, then the getups.
    { "melee.free_re6_dodge_duck", "Esquive sur place (RE6)", kRe6EvadeBank, 5, 0, Reaction::BlowOff, 1.0f, 0.0f, false, false, 1.0f, 0.0f, 0.97f },
    { "melee.free_re6_dodge_forward", "Esquive avant (RE6)", kRe6EvadeBank, 0, 0, Reaction::BlowOff, 1.0f, 0.0f, false, false, 1.0f, 0.0f, 0.97f },
    { "melee.free_re6_dodge_back", "Esquive arrière (RE6)", kRe6EvadeBank, 1, 0, Reaction::BlowOff, 1.0f, 0.0f, false, false, 1.0f, 0.0f, 0.97f },
    { "melee.free_re6_dodge_left", "Esquive gauche (RE6)", kRe6EvadeBank, 2, 0, Reaction::BlowOff, 1.0f, 0.0f, false, false, 1.0f, 0.0f, 0.97f },
    { "melee.free_re6_dodge_right", "Esquive droite (RE6)", kRe6EvadeBank, 3, 0, Reaction::BlowOff, 1.0f, 0.0f, false, false, 1.0f, 0.0f, 0.97f },
    { "melee.free_re6_slide", "Glissade (RE6)", kRe6EvadeBank, 4, 0, Reaction::BlowOff, 1.0f, 0.0f, false, false, 1.0f, 0.0f, 0.55f },  // frame 60: still sliding, the hips at the getup's height; after it he only sinks and stops
    { "melee.free_re6_getup", "Relevé sur place (RE6)", kRe6EvadeBank, 8, 0, Reaction::BlowOff, 1.0f, 0.0f, false, false },
    { "melee.free_re6_getup_slide", "Relevé après glissade (RE6)", kRe6EvadeBank, 9, 0, Reaction::BlowOff, 1.0f, 0.0f, false, false },
    { "melee.free_re6_getup_forward", "Relevé avant (RE6)", kRe6EvadeBank, 10, 0, Reaction::BlowOff, 1.0f, 0.0f, false, false },
    { "melee.free_re6_getup_left", "Relevé gauche (RE6)", kRe6EvadeBank, 11, 0, Reaction::BlowOff, 1.0f, 0.0f, false, false },
    { "melee.free_re6_getup_right", "Relevé droite (RE6)", kRe6EvadeBank, 12, 0, Reaction::BlowOff, 1.0f, 0.0f, false, false },
    { "melee.free_re6_getup_back_left", "Relevé arrière gauche (RE6)", kRe6EvadeBank, 13, 0, Reaction::BlowOff, 1.0f, 0.0f, false, false },
    { "melee.free_re6_getup_back_right", "Relevé arrière droite (RE6)", kRe6EvadeBank, 14, 0, Reaction::BlowOff, 1.0f, 0.0f, false, false },
    { "melee.free_re6_rise", "Relevé de l'esquive sur place (RE6)", kRe6EvadeBank, 15, 0, Reaction::BlowOff, 1.0f, 0.0f, false, false },
    // On the ground (user, 2026-11-09: "the lateral rolls and RE6's back dash from the ground on a shortcut"; re6_evade.lmt 43 / 44 BhA A8 / AA, 45 BhB 4E,
    // 47 BhB 22): the rolls and the back dash end lying (down again with the aim held, else the getup), the back roll ends standing. Played by "Au sol :
    // roulade ou dash arrière (RE6)"; 4E first taken for the back dash was "the back roll of a getup, keep it in place" (user).
    { "melee.free_re6_ground_roll_left", "Roulade au sol gauche (RE6)", kRe6EvadeBank, 43, 0, Reaction::BlowOff, 1.0f, 0.0f, false, false, 1.0f, 0.0f, 0.97f },
    { "melee.free_re6_ground_roll_right", "Roulade au sol droite (RE6)", kRe6EvadeBank, 44, 0, Reaction::BlowOff, 1.0f, 0.0f, false, false, 1.0f, 0.0f, 0.97f },
    { "melee.free_re6_ground_back_roll", "Roulade arrière de relevé (RE6)", kRe6EvadeBank, 45, 0, Reaction::BlowOff, 1.0f, 0.0f, false, false },
    { "melee.free_re6_ground_back_dash", "Dash arrière au sol (RE6)", kRe6EvadeBank, 47, 0, Reaction::BlowOff, 1.0f, 0.0f, false, false, 1.0f, 0.0f, 0.97f },
    // "Se baisser en visant" (user, 2026-11-09: "Chris goes down while aiming, the pose frozen, another key than RE6's dodge"): the dodge in place cut at its
    // lowest frame (16 of 34), the pose held (re6_evade.lmt 46) while the aim is, then the rest of that dodge.
    { "melee.free_re6_crouch", "Se baisser (pose figée)", kRe6EvadeBank, 5, 0, Reaction::BlowOff, 1.0f, 0.0f, false, false, 1.0f, 0.0f, 0.47f },
    { "melee.free_re6_crouch_rise", "Se relever (pose figée)", kRe6EvadeBank, 5, 0, Reaction::BlowOff, 1.0f, 0.0f, false, false, 1.0f, 0.0f, 1.0f, 0.47f },
    // Research (user, 2026-11-09): "Test : corps à corps de RE6 (AcA)" plays the test bank's motion g_re6TestIndex (no shortcut row).
    { "melee.re6_melee_test_move", "Test : corps à corps de RE6", kRe6MeleeBank, 0xFFFF, 0, Reaction::BlowOff, 1.0f, 0.0f, false, false },
    // RE6's moves named by the user in the test bank (docs/RE6_MELEE.md; re6_melee.lmt's index, played from bank 8 as the test). The blow
    // windows from RE6's own events (the attack type's bit) and the limb's reach (scratchpad reach.py, 2026-11-09).
    // The counter against leaping enemies (n° 6, AcA 0C: the right fist down at frames 8-16, 78 cm ahead at 111 cm; RE6's window 8-12),
    // with a two-handed weapon n° 7 (AcA 0E, window 8-12): Jill's and Josh's throws become it on dogs, lickers and spider / flying
    // parasites (StartCombatMove; user, 2026-11-09: "the RE6 counter against leaping enemies replaces Jill's and Josh's throws, as a
    // counter or in the free melee, on dogs, spider parasites, flying parasites and lickers").
    { "melee.free_re6_counter_leap", "Contre RE6 (ennemis qui sautent)", kRe6MeleeBank, 6, 600, Reaction::BlowOff, 0.075f, 0.15f },
    { "melee.free_re6_counter_leap_long", "Contre RE6 avec une arme à deux mains (ennemis qui sautent)", kRe6MeleeBank, 7, 600,
      Reaction::BlowOff, 0.094f, 0.165f },
    // The Arm Fronts of RE6's characters (kicks; user, 2026-11-09: "add them to the free melee under each one and to the melee swap").
    { "melee.free_re6_leon_arm_front", "Arm Front de Leon (RE6)", kRe6MeleeBank, 8, 400, Reaction::Recoil, 0.23f, 0.36f },
    { "melee.free_re6_jake_arm_front", "Arm Front de Jake (RE6)", kRe6MeleeBank, 9, 400, Reaction::Recoil, 0.336f, 0.416f },
    { "melee.free_re6_ada_arm_front", "Arm Front d'Ada (RE6)", kRe6MeleeBank, 10, 400, Reaction::Recoil, 0.398f, 0.53f },
    { "melee.free_re6_helena_arm_front", "Arm Front d'Helena (RE6)", kRe6MeleeBank, 11, 400, Reaction::Recoil, 0.333f, 0.429f },
    // The Grounds (blows on a downed enemy; user, 2026-11-09): Leon's (n° 12, AcA 2C, RE6's blow event frames 34-38 of 106), everyone's
    // with a two-handed weapon (n° 13, AcA 2E, 44-50 of 159) and with the knife (n° 14, AcA 30, 58-64 of 172): "Ground de RE6 avec
    // une arme à deux mains ou le couteau" turns the game's Ground into the last two (Re6GroundRequest).
    { "melee.free_re6_leon_ground", "Ground de Leon (RE6)", kRe6MeleeBank, 12, 400, Reaction::Ground, 0.30f, 0.40f },
    { "melee.free_re6_ground_attack_long", "Ground avec une arme à deux mains (RE6)", kRe6MeleeBank, 13, 400, Reaction::Ground,
      0.264f, 0.327f },
    { "melee.free_re6_ground_attack_knife", "Ground au couteau (RE6)", kRe6MeleeBank, 14, 400, Reaction::Ground, 0.326f, 0.384f },
    // The RE6 melee (user, 2026-11-09; docs/RE6_MELEE.md): the characters' two-blow combos (a light first blow, a stronger second), the
    // No melee targeting for the front series, the sprint attacks and the elbows (user, 2026-11-09: lock false, played where he faces);
    // the series' two blows turned to the nearest enemy with "Ciblage automatique de la série (RE6)" (Re6SeriesMove, user 2026-11-12).
    // two-handed weapon's, the sprint attacks, the back elbows, the blow without stamina, the crate blows. Windows from RE6's blow events.
    { "melee.free_re6_chris_combo1", "Chris : 1er coup de sa série (RE6)", kRe6MeleeBank, 32, 150, Reaction::Re6Light, 0.24f, 0.38f, false, false },
    { "melee.free_re6_chris_combo2", "Chris : 2e coup de sa série (RE6)", kRe6MeleeBank, 33, 400, Reaction::Re6Strong, 0.33f, 0.46f, false, false },
    { "melee.free_re6_leon_combo1", "Leon : 1er coup de sa série (RE6)", kRe6MeleeBank, 0, 150, Reaction::Re6Light, 0.247f, 0.382f, false, false },
    { "melee.free_re6_leon_combo2", "Leon : 2e coup de sa série (RE6)", kRe6MeleeBank, 2, 400, Reaction::Re6Strong, 0.167f, 0.31f, false, false },
    { "melee.free_re6_helena_combo1", "Helena : 1er coup de sa série (RE6)", kRe6MeleeBank, 38, 150, Reaction::Re6Light, 0.396f, 0.505f, false, false },
    { "melee.free_re6_helena_combo2", "Helena : 2e coup de sa série (RE6)", kRe6MeleeBank, 39, 400, Reaction::Re6Strong, 0.26f, 0.40f, false, false },
    { "melee.free_re6_jake_combo1", "Jake : 1er coup de sa série (RE6)", kRe6MeleeBank, 43, 150, Reaction::Re6Light, 0.22f, 0.33f, false, false },
    { "melee.free_re6_jake_combo2", "Jake : 2e coup de sa série (RE6)", kRe6MeleeBank, 44, 400, Reaction::Re6Strong, 0.16f, 0.31f, false, false },
    // Sherry's (user, 2026-11-12, replaying the characters in RE6: "I had swapped her first and second blows"): n° 42 first, n° 41
    // second (the ids kept: the shortcuts and the table's lines follow the blow's place in the series).
    { "melee.free_re6_common_x41_1", "Sherry : 1er coup de sa série (RE6)", kRe6MeleeBank, 42, 150, Reaction::Re6Light, 0.374f,
      0.523f, false, false },
    { "melee.free_re6_common_x41_2", "Sherry : 2e coup de sa série (RE6)", kRe6MeleeBank, 41, 400, Reaction::Re6Strong, 0.228f,
      0.33f, false, false },
    { "melee.free_re6_common_long1", "1er coup avec une arme à deux mains (RE6)", kRe6MeleeBank, 1, 200, Reaction::Re6Light, 0.283f,
      0.404f, false, false },
    { "melee.free_re6_common_long2", "2e coup avec une arme à deux mains (RE6)", kRe6MeleeBank, 3, 400, Reaction::Re6Strong, 0.396f,
      0.515f, false, false },
    { "melee.free_re6_common_shoulder", "Coup d'épaule en sprint (RE6)", kRe6MeleeBank, 4, 300, Reaction::Re6Sprint, 0.296f, 0.469f, false, false },
    { "melee.free_re6_common_jump_kick", "Coup de pied sauté en sprint (RE6)", kRe6MeleeBank, 5, 300, Reaction::Re6Sprint, 0.23f, 0.374f, false, false },
    { "melee.free_re6_common_sprint_var", "Coup de genou sauté en sprint (RE6)", kRe6MeleeBank, 36, 300, Reaction::Re6Sprint, 0.27f, 0.457f, false, false },
    { "melee.free_re6_common_elbow", "Coup de coude arrière (RE6)", kRe6MeleeBank, 30, 400, Reaction::Re6Elbow, 0.309f, 0.433f, true, false },
    { "melee.free_re6_common_elbow_var", "Coup de coude arrière, variante (RE6)", kRe6MeleeBank, 31, 400, Reaction::Re6Elbow, 0.322f,
      0.46f, true, false },
    { "melee.free_re6_common_tired", "Coup sans endurance (RE6)", kRe6MeleeBank, 27, 50, Reaction::Re6Tired, 0.193f, 0.269f, false, false },
    { "melee.free_re6_common_crate_high", "Coup de crosse sur une caisse en hauteur (RE6)", kRe6MeleeBank, 37, 100, Reaction::Re6Light,
      0.333f, 0.494f, false, false },
    { "melee.free_re6_common_crate_low", "Coup sur une caisse au sol (RE6)", kRe6MeleeBank, 47, 100, Reaction::Re6Light, 0.138f, 0.241f,
      false, false },
    // RE6's characters' moves without a synchronised victim (user, 2026-11-09, docs/RE6_MELEE.md): Chris's Arm Front, the Finishers
    // (the game's finish blow's power), the generic Help (Jake's), Jake's strikes while aiming; windows from RE6's blow events.
    { "melee.free_re6_chris_arm_front", "Arm Front de Chris (RE6)", kRe6MeleeBank, 34, 400, Reaction::Recoil, 0.304f, 0.400f },
    { "melee.free_re6_chris_finisher", "Finisher Front de Chris (RE6)", kRe6MeleeBank, 78, 3000, Reaction::BlowOff, 0.262f, 0.415f },
    { "melee.free_re6_leon_finisher", "Finisher Front de Leon (RE6)", kRe6MeleeBank, 66, 3000, Reaction::BlowOff, 0.142f, 0.219f },
    { "melee.free_re6_helena_finisher", "Finisher Front d'Helena (RE6)", kRe6MeleeBank, 72, 3000, Reaction::BlowOff, 0.170f, 0.270f },
    { "melee.free_re6_piers_finisher", "Finisher Front de Piers (RE6)", kRe6MeleeBank, 84, 3000, Reaction::BlowOff, 0.264f, 0.337f },
    { "melee.free_re6_jake_finisher", "Finisher Front de Jake (RE6)", kRe6MeleeBank, 95, 3000, Reaction::BlowOff, 0.179f, 0.256f },
    { "melee.free_re6_sherry_finisher", "Finisher de Sherry (RE6)", kRe6MeleeBank, 102, 3000, Reaction::BlowOff, 0.243f, 0.467f },
    { "melee.free_re6_ada_finisher", "Finisher d'Ada (RE6)", kRe6MeleeBank, 109, 3000, Reaction::BlowOff, 0.250f, 0.370f },
    { "melee.free_re6_agent_finisher", "Finisher de l'agent (RE6)", kRe6MeleeBank, 115, 3000, Reaction::BlowOff, 0.247f, 0.298f },
    { "melee.free_re6_jake_help", "Help de Jake (RE6)", kRe6MeleeBank, 53, 300, Reaction::Recoil, 0.275f, 0.396f },
    { "melee.free_re6_jake_leg_front", "Leg Front de Jake (RE6)", kRe6MeleeBank, 119, 400, Reaction::BlowOff, 0.133f, 0.248f },
    { "melee.free_re6_jake_hook_right", "Crochet droit de Jake en visant (RE6)", kRe6MeleeBank, 124, 150, Reaction::Re6Light, 0.000f, 0.227f },
    { "melee.free_re6_jake_hook_left", "Crochet gauche de Jake en visant (RE6)", kRe6MeleeBank, 125, 150, Reaction::Re6Light, 0.218f, 0.436f },
    { "melee.free_re6_jake_kick", "Coup de pied de Jake (RE6)", kRe6MeleeBank, 126, 300, Reaction::Recoil, 0.364f, 0.523f },
    { "melee.free_re6_jake_strike", "Frappe de Jake (RE6)", kRe6MeleeBank, 127, 300, Reaction::Re6Strong, 0.355f, 0.620f },
    { "melee.free_re6_jake_sweep", "Balayage de Jake (RE6)", kRe6MeleeBank, 128, 300, Reaction::BlowOff, 0.252f, 0.360f },
    { "melee.free_re6_jake_last_strike", "Dernière frappe de Jake en visant (RE6)", kRe6MeleeBank, 129, 500, Reaction::BlowOff, 0.288f, 0.366f },
    { "melee.free_re6_jake_clear_kick", "Coup de pied dégagé de Jake (RE6)", kRe6MeleeBank, 133, 400, Reaction::BlowOff, 0.267f, 0.383f },
    // RE6's synchronised moves (user, 2026-11-09: Head Flash / Leg Back "with the enemy's victim reaction", Jake's Ground "one option,
    // the trainer chooses by the enemy's position"): the enemy plays its side (kRe6PairVictim + its re6_melee.lmt index) 1 m in front of
    // player 1, facing him, held by the pair lock; the blow at the victim side's damage mark (its event 0x19).
    { "melee.free_re6_leon_leg_back", "Leg Back de Leon (RE6)", kRe6MeleeBank, 63, 600, Reaction::KnockDown, 0.362f, 0.409f, false, true,
      1.0f, 0.0f, 1.0f, 0.0f, kRe6PairVictim + 61 },
    { "melee.free_re6_leon_head_flash", "Head Flash de Leon (RE6)", kRe6MeleeBank, 64, 500, Reaction::KnockDown, 0.776f, 0.814f, false, true,
      1.0f, 0.0f, 1.0f, 0.0f, kRe6PairVictim + 62 },
    { "melee.free_re6_helena_leg_back", "Leg Back d'Helena (RE6)", kRe6MeleeBank, 69, 600, Reaction::KnockDown, 0.439f, 0.474f, false, true,
      1.0f, 0.0f, 1.0f, 0.0f, kRe6PairVictim + 67 },
    { "melee.free_re6_helena_head_flash", "Head Flash d'Helena (RE6)", kRe6MeleeBank, 70, 500, Reaction::KnockDown, 0.745f, 0.783f, false, true,
      1.0f, 0.0f, 1.0f, 0.0f, kRe6PairVictim + 68 },
    { "melee.free_re6_chris_head_flash", "Head Flash de Chris (RE6)", kRe6MeleeBank, 76, 500, Reaction::KnockDown, 0.593f, 0.622f, false, true,
      1.0f, 0.0f, 1.0f, 0.0f, kRe6PairVictim + 149 },  // 149: Chris 24 to frame 137 + the J'avo's fall onto its back em1000_g00 3E (user, 2026-11-10)
    { "melee.free_re6_piers_leg_back", "Leg Back de Piers (RE6)", kRe6MeleeBank, 81, 600, Reaction::KnockDown, 0.157f, 0.188f, false, true,
      1.0f, 0.0f, 1.0f, 0.0f, kRe6PairVictim + 79 },
    { "melee.free_re6_piers_head_flash", "Head Flash de Piers (RE6)", kRe6MeleeBank, 82, 500, Reaction::KnockDown, 0.622f, 0.667f, false, true,
      1.0f, 0.0f, 1.0f, 0.0f, kRe6PairVictim + 80 },
    { "melee.free_re6_jake_leg_back", "Leg Back de Jake (RE6)", kRe6MeleeBank, 86, 600, Reaction::KnockDown, 0.350f, 0.378f, false, true,
      1.0f, 0.0f, 1.0f, 0.0f, kRe6PairVictim + 85 },
    { "melee.free_re6_jake_head_flash", "Head Flash de Jake (RE6)", kRe6MeleeBank, 91, 500, Reaction::KnockDown, 0.497f, 0.534f, false, true,
      1.0f, 0.0f, 1.0f, 0.0f, kRe6PairVictim + 87 },
    { "melee.free_re6_jake_ground", "Ground de Jake (RE6)", kRe6MeleeBank, 92, 400, Reaction::KnockDown, 0.559f, 0.592f, false, true,
      1.0f, 0.0f, 1.0f, 0.0f, kRe6PairVictim + 88 },
    { "melee.free_re6_jake_ground_belly", "Ground de Jake, ennemi sur le ventre (RE6)", kRe6MeleeBank, 93, 400, Reaction::KnockDown, 0.616f, 0.645f, false, true,
      1.0f, 0.0f, 1.0f, 0.0f, kRe6PairVictim + 89 },
    { "melee.free_re6_sherry_leg_back", "Leg Back de Sherry (RE6)", kRe6MeleeBank, 99, 600, Reaction::KnockDown, 0.504f, 0.557f, false, true,
      1.0f, 0.0f, 1.0f, 0.0f, kRe6PairVictim + 96 },
    { "melee.free_re6_sherry_head_flash", "Head Flash de Sherry (RE6)", kRe6MeleeBank, 100, 500, Reaction::KnockDown, 0.426f, 0.468f, false, true,
      1.0f, 0.0f, 1.0f, 0.0f, kRe6PairVictim + 97 },
    { "melee.free_re6_ada_head_flash", "Head Flash d'Ada (RE6)", kRe6MeleeBank, 104, 500, Reaction::KnockDown, 0.367f, 0.396f, false, true,
      1.0f, 0.0f, 1.0f, 0.0f, kRe6PairVictim + 103 },
    { "melee.free_re6_ada_leg_back", "Leg Back d'Ada (RE6)", kRe6MeleeBank, 106, 600, Reaction::KnockDown, 0.458f, 0.504f, false, true,
      1.0f, 0.0f, 1.0f, 0.0f, kRe6PairVictim + 105 },
    // RE6's counters (user, 2026-11-09: Piers's, Chris's, Jake's, Leon's, Ada's "in the RE6 counter's dropdown and the random"; the
    // bayonet's with a two-handed weapon only): the RE6 parry's ripostes (parry.cpp), the parried state as their reaction.
    { "melee.free_re6_counter_piers", "Contre de Piers (RE6)", kRe6MeleeBank, 54, 500, Reaction::Re6Counter, 0.396f, 0.515f },
    { "melee.free_re6_counter_chris", "Contre de Chris (RE6)", kRe6MeleeBank, 55, 500, Reaction::Re6Counter, 0.376f, 0.495f },
    // Its blow at the left elbow's rise (user, 2026-11-10: "its damage and blow sound too early: with the elbow"; research/re6_long_strike/
    // elbow.py: the right arm's parry on frames 0-18, the left elbow up to the head's height on 29-32, fastest at 31): frames 30-33.
    { "melee.free_re6_counter_jake", "Contre de Jake (RE6)", kRe6MeleeBank, 58, 500, Reaction::Re6Counter, 0.297f, 0.327f },
    // Its kick (user, 2026-11-11: "the sound and the damage come a hair late"; re6_melee 59, 99 f: the right foot fastest 19-23, at the
    // head's height, leg stretched, on 24-25, held up to 45): from frame 28 (was 40).
    { "melee.free_re6_counter_leon", "Contre de Leon (RE6)", kRe6MeleeBank, 59, 500, Reaction::Re6Counter, 0.283f, 0.404f },
    { "melee.free_re6_counter_ada", "Contre d'Ada (RE6)", kRe6MeleeBank, 60, 500, Reaction::Re6Counter, 0.205f, 0.308f },
    { "melee.free_re6_counter_bayonet", "Contre à la baïonnette (RE6)", kRe6MeleeBank, 56, 500, Reaction::Re6Counter, 0.426f, 0.545f },
    // RE6's sweep against grabs (n° 57, AcA 9A: the right foot low 1.07 m ahead at frame 36 of 111): "Parade RE6 : balayage contre les
    // saisies", the Majini tripped (ForceMajiniState 19).
    { "melee.free_re6_counter_sweep", "Balayage contre les saisies (RE6)", kRe6MeleeBank, 57, 300, Reaction::Re6Trip, 0.27f, 0.378f },
    // RE6's half-turn in the slide (user, 2026-11-09; re6_evade.lmt 51, 52 with two hands): backwards held during a slide (TickRe6SlideTurn).
    { "melee.free_re6_slide_turn", "Demi-tour en glissade (RE6)", kRe6EvadeBank, 51, 0, Reaction::BlowOff, 1.0f, 0.0f, false, false, 1.0f, 0.0f, 0.9f },
    // Chris's RE6 Leg Back (user, 2026-11-10: "I told you to put anim 46 as Chris RE6's Leg Back"): AcA 80 (n° 46, 197 frames) with the
    // J'avo's side em1000CoC 80 (re6_melee.lmt 165, 255 frames: the knee given at ~24, down to the ground from 152). Two blows (user, 2026-11-10:
    // "the blow's sound at the kick in the leg, then a second blow + a grunt on the downward elbow"; measured on his skeleton: the right
    // foot fastest at frames 18-19, the right elbow coming down fastest at 98-101): the kick 19-23, its impact alone; the elbow 100-104, its
    // impact and his grunt (the hit windows' `silent`); 300 each (600 before, at frame 152 - the J'avo reaching the ground).
    { "melee.free_re6_chris_leg_back", "Leg Back de Chris (RE6)", kRe6MeleeBank, 46, 300, Reaction::KnockDown, 0.096f, 0.117f, false, true,
      0.508f, 0.528f, 1.0f, 0.0f, kRe6PairVictim + 165 },
    // RE6's knife counter and throat cut (user, 2026-11-09, recorded: "I just made a knife counter", "the throat cut"; the next RE6
    // features): AcA 5A (n° 28, 191 f) with the J'avo's side em1000CoC 5A (re6_melee 162, 367 f) and AcA 5C (n° 29, 171 f, the knife's Leg
    // Back: from behind) with CoC 5C (163, 314 f). Their blow is the event bit 29 of block 0x34, one frame with its power (as Chris's Leg
    // Back's elbow at 101, 800): the counter's at 51 (550), the throat cut's at 80 (3000). The knife in hand through them (KnifeIntoHand).
    { "melee.free_re6_common_knife_counter", "Contre au couteau (RE6)", kRe6MeleeBank, 28, 550, Reaction::KnockDown, 0.267f, 0.293f,
      false, true, 1.0f, 0.0f, 1.0f, 0.0f, kRe6PairVictim + 162 },
    { "melee.free_re6_common_throat_cut", "Égorgement au couteau (RE6)", kRe6MeleeBank, 29, 3000, Reaction::KnockDown, 0.468f, 0.491f,
      false, true, 1.0f, 0.0f, 1.0f, 0.0f, kRe6PairVictim + 163 },
    // RE6's special counters on armed J'avo (user, 2026-11-10: "the special counters"; tools/import_re6_melee.py): the machete disarm, Chris
    // em1000_gcob CE / CF (re6_melee 168, 181 f) with the J'avo's em1000_gcca D2 / D3 (169, 391 f) - he kills it with its own blade: the
    // knife in hand as that blade (Re6KnifePair), the kill at his right arm's fast swing, frames 126-131 (research/re6_long_strike/
    // elbow.py); the gun counter, Chris em1000_gcob D0 / D1 (170, 101 f) with the J'avo's gcob 24 / 25 then g00 C2 / C3 (171, 320 f): his
    // left fist's blow at frames 51-54 (27 cm / frame).
    // Its blow where the knife goes in (user, 2026-11-11: "the knife's sound comes after the knife is planted in the body", then "still
    // at least a second too late"): both fists go down from 140 to 87 cm on frames 30-44 (research/re6_long_strike/elbow.py 168; set at
    // 40: "too early, it is not when both hands go down that he runs it through"), then thrust forward from 39 to 61 cm ahead on 44-56,
    // furthest at 56-58 - the knife going in: frames 54-59 (the swing at 124-132 comes after, RE6's event bit 29 at 98-105), then "a
    // little too early, at the thrust's start: wait until the knife is seen going in": frames 60-65.
    { "melee.free_re6_common_machete_counter", "Désarmement à la machette (RE6)", kRe6MeleeBank, 168, 3000, Reaction::KnockDown,
      0.331f, 0.359f, false, true, 1.0f, 0.0f, 1.0f, 0.0f, kRe6PairVictim + 169 },
    { "melee.free_re6_common_gun_counter", "Contre de l'arme à feu (RE6)", kRe6MeleeBank, 170, 600, Reaction::KnockDown, 0.505f,
      0.535f, false, true, 1.0f, 0.0f, 1.0f, 0.0f, kRe6PairVictim + 171 },
    // RE6's armed-zombie counters (user, 2026-11-10, recorded in RE6 with Jake on Urban Chaos: "the counters against the clubs, the wrenches
    // and the axes", and "the weapon steal after a prompt"; tools/import_re6_melee.py, MODLOG "RE6's armed-zombie counters"): em5000_zob
    // 50 (re6_melee 172, 241 f) with the zombie's em5000_bhb 50 (173, 341 f), zob 52 (174, 236 f) with bhb 52 (175, 336 f) - the weapon
    // in the player's hand from frame 135 -, the steal zob 5A (176, 194 f) with bhb 5A (177, 179 f) - in his hand from frame 85. Their
    // blow is the player side's event bit 29 (one frame, its power): 128 (1000), 111 (100), 80 (1000); the zombie's damage window
    // (its bit 25) starts there too. Both sides start from the same origin (kRe6PairPlaces 0).
    { "melee.free_re6_common_club_counter_1", "Contre contre massue, clé ou hache 1 (RE6)", kRe6MeleeBank, 172, 1000,
      Reaction::KnockDown, 0.531f, 0.548f, false, true, 1.0f, 0.0f, 1.0f, 0.0f, kRe6PairVictim + 173 },
    { "melee.free_re6_common_club_counter_2", "Contre contre massue, clé ou hache 2 (RE6)", kRe6MeleeBank, 174, 100,
      Reaction::KnockDown, 0.470f, 0.487f, false, true, 1.0f, 0.0f, 1.0f, 0.0f, kRe6PairVictim + 175 },
    { "melee.free_re6_common_weapon_steal", "Vol d'arme (RE6)", kRe6MeleeBank, 176, 1000, Reaction::KnockDown, 0.412f, 0.433f, false,
      true, 1.0f, 0.0f, 1.0f, 0.0f, kRe6PairVictim + 177 },
    // RE6's environmental executions (user, 2026-11-11, recorded in RE6: "the wall at the side" AcA 3E, "the barrier at the side" AcA 42, a
    // table / barrier from the front AcA 44; tools/import_re6_melee.py: n° 19 / 21 / 22 with the J'avo's em1000CoC 3E / 42 / 44 at 154 /
    // 156 / 157). The blow where the J'avo's head stops against the obstacle (research/re6_live/env_wall.py): the wall at frame 38 (its
    // head pushed 120 cm on to it), the tables at 46-47 (the head down on the top) and 43-44.
    { "melee.free_re6_common_env_wall", "Exécution contre un mur (RE6)", kRe6MeleeBank, 19, 3000, Reaction::KnockDown, 0.294f,
      0.325f, false, true, 1.0f, 0.0f, 1.0f, 0.0f, kRe6PairVictim + 154 },
    { "melee.free_re6_common_env_table_side", "Exécution contre une barrière, de côté (RE6)", kRe6MeleeBank, 21, 3000,
      Reaction::KnockDown, 0.319f, 0.348f, false, true, 1.0f, 0.0f, 1.0f, 0.0f, kRe6PairVictim + 156 },
    { "melee.free_re6_common_env_table_front", "Exécution contre une table ou une barrière, de face (RE6)", kRe6MeleeBank, 22, 3000,
      Reaction::KnockDown, 0.286f, 0.313f, false, true, 1.0f, 0.0f, 1.0f, 0.0f, kRe6PairVictim + 157 },
    // From a height (user, 2026-11-11: "from below, the enemy facing me" AcA 36, "from below, the enemy's back" AcA 38, "from above" AcA 3A;
    // AcA 3C from above on its back not recorded): n° 15-18 with CoC 36-3C at 150-153. Their blow (research/re6_live/env_wall.py): from
    // below facing, its head on the floor at frame 134 of the J'avo's side; from below from behind, its face on the ledge's top at 94;
    // from above, its head on the floor at 66 (player 1 landing on it).
    { "melee.free_re6_common_env_below_facing", "Exécution par le dessous, ennemi de face (RE6)", kRe6MeleeBank, 15, 3000,
      Reaction::KnockDown, 0.936f, 0.965f, false, true, 1.0f, 0.0f, 1.0f, 0.0f, kRe6PairVictim + 150 },
    { "melee.free_re6_common_env_below_behind", "Exécution par le dessous, ennemi de dos (RE6)", kRe6MeleeBank, 16, 3000,
      Reaction::KnockDown, 0.609f, 0.636f, false, true, 1.0f, 0.0f, 1.0f, 0.0f, kRe6PairVictim + 151 },
    { "melee.free_re6_common_env_above_facing", "Exécution par le dessus, ennemi de face (RE6)", kRe6MeleeBank, 17, 3000,
      Reaction::KnockDown, 0.374f, 0.398f, false, true, 1.0f, 0.0f, 1.0f, 0.0f, kRe6PairVictim + 152 },
    { "melee.free_re6_common_env_above_behind", "Exécution par le dessus, ennemi de dos (RE6)", kRe6MeleeBank, 18, 3000,
      Reaction::KnockDown, 0.374f, 0.398f, false, true, 1.0f, 0.0f, 1.0f, 0.0f, kRe6PairVictim + 153 },
    // The kick into the void (user, 2026-11-16: "the RE6 kick that makes the enemy fall into the void, in those cases" - a drop's invisible
    // wall; then "you took the wrong animation: the fall over a barrier, not the kick"): n° 40 (AcA 72, 70 frames, its blow event 0x33 at
    // frame 18: "a kick to make an enemy fall from a ledge, a prompt from any position, the enemy near the edge"). Its enemy blown off over
    // the edge, dead when it lands (LedgeKickFall).
    { "melee.free_re6_common_ledge_kick", "Coup de pied dans le vide (RE6)", kRe6MeleeBank, 40, 3000, Reaction::BlowOff, 0.23f, 0.30f },
    // Over a barrier (user, 2026-11-16: "it is rather a barrier" - a barrier over a drop, its invisible wall above it): n° 25 / 26 (AcA 4A /
    // 4C, 107 frames) with the J'avo's CoC 4A / 4C (re6_melee 160 / 161, 148 frames: "pushed into the void near an edge with a low
    // barrier", then a 15 m fall). The J'avo moved by the push from frame 12 (env_push_off.py); its fall handed to the game at the edge.
    { "melee.free_re6_common_env_barrier_behind", "Par-dessus la barrière dans le vide, ennemi de dos (RE6)", kRe6MeleeBank, 25, 3000,
      Reaction::KnockDown, 0.12f, 0.19f, false, true, 1.0f, 0.0f, 1.0f, 0.0f, kRe6PairVictim + 160 },
    { "melee.free_re6_common_env_barrier_facing", "Par-dessus la barrière dans le vide, ennemi de face (RE6)", kRe6MeleeBank, 26, 3000,
      Reaction::KnockDown, 0.12f, 0.19f, false, true, 1.0f, 0.0f, 1.0f, 0.0f, kRe6PairVictim + 161 },
    // RE4 remake's crouch down / stand up (re4r_crouch.lmt 9 / 10: Leon's switching_crouch / switching_stand; user, 2026-11-13: "he still
    // crouches with RE6's animation, it should be RE4's"): played by the crouch key (TickRe6Shortcuts), their ends in Re6EvadeEnded.
    // Cut just before its end (a move left to its last frame ends "over", without its end handler: user, 2026-11-13, "after standing up I
    // cannot crouch any more, he teleports up").
    { "melee.free_re4r_crouch_down", "S'accroupir (RE4 Remake)", kRe4rCrouchBank, 9, 0, Reaction::BlowOff, 1.0f, 0.0f, false, false, 1.0f,
      0.0f, 0.95f },
    { "melee.free_re4r_crouch_up", "Se relever (RE4 Remake)", kRe4rCrouchBank, 10, 0, Reaction::BlowOff, 1.0f, 0.0f, false, false },
    // Chris's first blow of his combo on Wesker (user, 2026-11-12: "add to the free melee the first blow Chris makes in his combo against
    // Wesker, in Chris RE5's"): the combo prompt on a stunned Wesker (Shrink 0x68, its handler RVA 0x50C6C0) leads player 1 into
    // cEm80ActSyutoRevGo_PL, whose set-up (VA 0x91DF50, its vtable +0x18) plays em80_pl base + 6 / 5 / 8 / 7 for its steps 0-3 (the base 0
    // for Chris: his counter's event reads it the same way for its 0x01). Step 0, 0x06 (91 frames, in place): his left fist thrown at head
    // height 64 cm ahead over frames 16-20, fastest at 20 (scratchpad combo_limbs.py).
    // Since 2026-12-01 the first blow of "Combo de Chris (RE5)" too (its id kept: the user's shortcut and table line), light as
    // the combos' first blows (was 300, Recoil).
    { "melee.free_chris_wesker_combo_1", "Chris : 1er coup de son combo contre Wesker (RE5)", kWeskerPlayerBank, 0x06, 150,
      Reaction::Re6Light, 0.16f, 0.25f, false, false },
    // "Réparer le couteau en main (recharger)"'s animation (no row of its own): RE9's axe sharpening, its upper body (user, 2026-11-17:
    // "since we go to RE9, change the upper animation for the axe's sharpening instead of a handgun reload"; was the handgun's reload).
    // Cut once the stone is back in the pocket (user, 2026-11-18: "cut the sharpening's animation once he has put the stone in his pocket:
    // the weapon is hard to place in Chris's hand while he looks at it, and it is no use"): its sound at 255, Leon's hands still from ~280
    // of 544 (the repair itself counted from 180, knife_icon.cpp kRepairDoneAt); at 280 "too late, he already looks: cut as soon as his left
    // hand reaches the pocket" - 255, the put-away sound.
    { "melee.free_knife_repair_anim", "Réparation du couteau", kTacticalBank, 2, 0, Reaction::BlowOff, 1.0f, 0.0f, false,
      false, 1.0f, 0.0f, 255.0f / 544.0f },
    // Leon's RE4 Remake back grab escapes (user, 2026-11-13: "the back escape with its victim, to replace the beta back throw"): chc0 0070
    // (A: his left elbow back into the Ganado at frames 26-34, then he throws it over: on the ground by frame 100) and 0071 (B: his right
    // elbow swung up into its face at 56-62, the Ganado staggers and stays up), re4r_leon_grab_moves 9 / 10 with the Ganado's sides
    // re4_pairs_shared_origin 18 / 20 (tools/re4r_pair_victim.py: 28 / 30 cm behind him, facing his way); ended once he stands still
    // (research/re4r_anims/back_escape_limbs.py: from 144 / 132).
    { "melee.free_leon_r_escape_back", "Libération de dos de Leon A (RE4 Remake)", kRe4rGrabBank, 9, 100, Reaction::KnockDown, 0.16f, 0.24f,
      false, true, 1.0f, 0.0f, 0.88f, 0.0f, 18 },
    { "melee.free_leon_r_escape_back_b", "Libération de dos de Leon B (RE4 Remake)", kRe4rGrabBank, 10, 100, Reaction::KnockDown, 0.39f,
      0.45f, false, true, 1.0f, 0.0f, 0.94f, 0.0f, 20 },
    // RE3 remake's dodges (user, 2026-11-13: "RE3 remake: the perfect dodge's sound and visual effect, and the dodges in every direction"):
    // Jill's normal dodges Escape_Step Short L0 / L90 / R90 / L180 (78 frames, upright again by 66) and her handgun aim's
    // HG_Hold_Escape_Step F / B / L / R (55 frames, upright by 47), re3r_jill_dodges.lmt 0-7: the "Dodge step" style; her perfect dodges
    // (rolls of 3.2-3.4 m) Escape L0 / L90 / R90 / L180 (111-122 frames) and HG_Hold_Escape F / B / L / R (109), slots 8-15: the "Dodge
    // RE3" style, and what a "Dodge step" dodge or a dodge in place becomes when it is perfect (perfect_dodge.cpp). research/re3r_anims:
    // tools/re4r_to_lmt.py with RE3's bone names.
    { "melee.free_re3_dodge_forward", "Esquive avant (RE3)", kRe3DodgeBank, 0, 0, Reaction::BlowOff, 1.0f, 0.0f, false, false, 1.0f, 0.0f,
      0.87f },
    { "melee.free_re3_dodge_left", "Esquive gauche (RE3)", kRe3DodgeBank, 1, 0, Reaction::BlowOff, 1.0f, 0.0f, false, false, 1.0f, 0.0f,
      0.87f },
    { "melee.free_re3_dodge_right", "Esquive droite (RE3)", kRe3DodgeBank, 2, 0, Reaction::BlowOff, 1.0f, 0.0f, false, false, 1.0f, 0.0f,
      0.87f },
    { "melee.free_re3_dodge_back", "Esquive arrière (RE3)", kRe3DodgeBank, 3, 0, Reaction::BlowOff, 1.0f, 0.0f, false, false, 1.0f, 0.0f,
      0.87f },
    { "melee.free_re3_aim_dodge_forward", "Esquive avant en visant (RE3)", kRe3DodgeBank, 4, 0, Reaction::BlowOff, 1.0f, 0.0f, false, false,
      1.0f, 0.0f, 0.87f },
    { "melee.free_re3_aim_dodge_back", "Esquive arrière en visant (RE3)", kRe3DodgeBank, 5, 0, Reaction::BlowOff, 1.0f, 0.0f, false, false,
      1.0f, 0.0f, 0.87f },
    { "melee.free_re3_aim_dodge_left", "Esquive gauche en visant (RE3)", kRe3DodgeBank, 6, 0, Reaction::BlowOff, 1.0f, 0.0f, false, false,
      1.0f, 0.0f, 0.87f },
    { "melee.free_re3_aim_dodge_right", "Esquive droite en visant (RE3)", kRe3DodgeBank, 7, 0, Reaction::BlowOff, 1.0f, 0.0f, false, false,
      1.0f, 0.0f, 0.87f },
    { "melee.free_re3_perfect_forward", "Esquive parfaite avant (RE3)", kRe3DodgeBank, 8, 0, Reaction::BlowOff, 1.0f, 0.0f, false, false,
      1.0f, 0.0f, 0.9f },
    { "melee.free_re3_perfect_left", "Esquive parfaite gauche (RE3)", kRe3DodgeBank, 9, 0, Reaction::BlowOff, 1.0f, 0.0f, false, false,
      1.0f, 0.0f, 0.9f },
    { "melee.free_re3_perfect_right", "Esquive parfaite droite (RE3)", kRe3DodgeBank, 10, 0, Reaction::BlowOff, 1.0f, 0.0f, false, false,
      1.0f, 0.0f, 0.9f },
    { "melee.free_re3_perfect_back", "Esquive parfaite arrière (RE3)", kRe3DodgeBank, 11, 0, Reaction::BlowOff, 1.0f, 0.0f, false, false,
      1.0f, 0.0f, 0.9f },
    { "melee.free_re3_aim_perfect_forward", "Esquive parfaite avant en visant (RE3)", kRe3DodgeBank, 12, 0, Reaction::BlowOff, 1.0f, 0.0f,
      false, false, 1.0f, 0.0f, 0.9f },
    { "melee.free_re3_aim_perfect_back", "Esquive parfaite arrière en visant (RE3)", kRe3DodgeBank, 13, 0, Reaction::BlowOff, 1.0f, 0.0f,
      false, false, 1.0f, 0.0f, 0.9f },
    { "melee.free_re3_aim_perfect_left", "Esquive parfaite gauche en visant (RE3)", kRe3DodgeBank, 14, 0, Reaction::BlowOff, 1.0f, 0.0f,
      false, false, 1.0f, 0.0f, 0.9f },
    { "melee.free_re3_aim_perfect_right", "Esquive parfaite droite en visant (RE3)", kRe3DodgeBank, 15, 0, Reaction::BlowOff, 1.0f, 0.0f,
      false, false, 1.0f, 0.0f, 0.9f },
    // Leon's knife escape from Mendez's hold (RE4 Remake chb5_jack_pl 0010_hold_knife_escape, re4r_leon_grab_moves.lmt 11; user, 2026-11-14:
    // "Mendez's escape against the Executioner and the DLC enemy"): held up by the throat until frame 80, he stabs, falls at 88, lands at
    // 104, gets up and is still from about 190 of 212. Lifted lower than in RE4 Remake (user: "Chris is lifted above the Executioner's head;
    // in RE5 about 60 cm": his hips 172 cm at frame 0, not 201) and swinging less, so that the Executioner's hand keeps his throat; its side
    // Mendez's (user: "add Mendez so that it does not wait"; re4_pairs_shared_origin.lmt 22, tools/re4r_mendez_pair.py: at its scale 1.25,
    // its right arm onto his throat by IK, cut at 300 frames), ending standing.
    { "melee.free_leon_r_escape_knife_mendez", "Libération au couteau de Leon contre Mendez (RE4 Remake)", kRe4rGrabBank, 11, 0,
      Reaction::BlowOff, 1.0f, 0.0f, false, true, 1.0f, 0.0f, 0.92f, 0.0f, 22 },
    // Leon's knife escape pinned on his back by a dog (RE4 Remake chd2_jack_pl 0010_holddawn_escape_ver knife, 258 frames,
    // research/re4r_anims/poc/re4r_leon_dog_moves.lmt 3 -> re4r_leon_grab_moves.lmt 12; user, 2026-11-14: "the dog's escape against the
    // lickers and the dogs"): on his back (hips 14 cm up, his head 48 cm behind his root: his feet towards the beast), he stabs, throws it
    // off and gets up from frame ~150, 70 cm back by its end. A licker plays the dog's side (2026-11-16: re4_pairs_shared_origin.lmt 24,
    // kLickerPuppet); a dog its own side since 2026-11-16 (26, g_dogPuppet).
    { "melee.free_leon_r_escape_knife_dog", "Libération au couteau de Leon contre un chien (RE4 Remake)", kRe4rGrabBank, 12, 0,
      Reaction::BlowOff, 1.0f, 0.0f, false, true, 1.0f, 0.0f, 1.0f, 0.0f, 24 },
    // Chris's side of the Ndesu's grab (user, 2026-11-22: "a series of hand sweeps ending in a grab and a synchronised animation where it
    // tries to eat Leon; two prompts, a classic struggle and a knife one"; "eaten = dead at once"): RE4 Remake's chf4_jack_pl (Leon in El
    // Gigante's hand) converted with his body lifted at the Ndesu's size (tools/re4r_to_lmt.py --lift 218.86, research/re4r_anims/poc/
    // re4r_ndesu_grab_chris.lmt -> re4r_leon_grab_moves.lmt 36-39, four of its 1-frame placeholders 28-39: appended as 94-97 the list no
    // longer fitted where it was and took re6_evade.lmt's room - RE6's rolls and slides lost, user 2026-11-22): held, the struggle's escape, the knife's escape, eaten. Started and
    // placed on the Ndesu's hand by ndesu_foot.cpp (StartNdesuGrabMove), never on a shortcut (out of the free melee table).
    { "melee.ndesu_grab_hold", "Saisie du Ndesu : tenu (Gigante, RE4 Remake)", kRe4rGrabBank, 36, 0, Reaction::BlowOff, 1.0f, 0.0f,
      false, false },
    { "melee.ndesu_grab_escape", "Saisie du Ndesu : libération en se débattant", kRe4rGrabBank, 37, 0, Reaction::BlowOff, 1.0f, 0.0f,
      false, false },
    { "melee.ndesu_grab_knife", "Saisie du Ndesu : libération au couteau", kRe4rGrabBank, 38, 0, Reaction::BlowOff, 1.0f, 0.0f,
      false, false },
    { "melee.ndesu_grab_dead", "Saisie du Ndesu : dévoré", kRe4rGrabBank, 39, 0, Reaction::BlowOff, 1.0f, 0.0f, false, false },
    // Caught by its left hand (user, 2026-11-22): RE4 Remake's mirror hold (jack_pl 0100 hold_F_start_Mirror, re4r_leon_grab_moves 32; the
    // mirrored escapes and eaten built at 33-35 stay unused: "only the grab's movement until Chris settles in the middle").
    { "melee.ndesu_grab_hold_m", "Saisie du Ndesu : tenu (main gauche)", kRe4rGrabBank, 32, 0, Reaction::BlowOff, 1.0f, 0.0f, false, false },
    // The climb on the kneeling Ndesu (user, 2026-11-22: "a prompt to climb on it as in RE4 and attack its plaga with the knife"): RE4
    // Remake's parasite_attack, Leon's side (re4r_ndesu_climb.lmt), played by ndesu_foot.cpp (StartNdesuClimbMove), the knife in hand.
    { "melee.ndesu_climb_f", "Monter sur le Ndesu : de face", kClimbBank, 0, 0, Reaction::BlowOff, 1.0f, 0.0f, false, false },
    { "melee.ndesu_climb_b", "Monter sur le Ndesu : de dos", kClimbBank, 1, 0, Reaction::BlowOff, 1.0f, 0.0f, false, false },
    { "melee.ndesu_climb_l", "Monter sur le Ndesu : par sa gauche", kClimbBank, 2, 0, Reaction::BlowOff, 1.0f, 0.0f, false, false },
    { "melee.ndesu_climb_r", "Monter sur le Ndesu : par sa droite", kClimbBank, 3, 0, Reaction::BlowOff, 1.0f, 0.0f, false, false },
    { "melee.ndesu_climb_idle", "Monter sur le Ndesu : sur son dos", kClimbBank, 4, 0, Reaction::BlowOff, 1.0f, 0.0f, false, false },
    { "melee.ndesu_climb_attack_a", "Monter sur le Ndesu : coup de couteau", kClimbBank, 5, 0, Reaction::BlowOff, 1.0f, 0.0f, false, false },
    { "melee.ndesu_climb_attack_b", "Monter sur le Ndesu : coup de couteau (B)", kClimbBank, 6, 0, Reaction::BlowOff, 1.0f, 0.0f, false, false },
    { "melee.ndesu_climb_attack_c", "Monter sur le Ndesu : coup de couteau (C)", kClimbBank, 7, 0, Reaction::BlowOff, 1.0f, 0.0f, false, false },
    { "melee.ndesu_climb_end", "Monter sur le Ndesu : descente", kClimbBank, 8, 0, Reaction::BlowOff, 1.0f, 0.0f, false, false },
    // The wrong button on its back (user, 2026-11-23: "record Leon's catch on the Gigante's back for when the QTE's key is missed"): RE4
    // (2005)'s Leon 193 (tools/re4_giant.py: re4r_ndesu_climb.lmt 9, in place; ndesu_foot.cpp places him by kThrowTable).
    { "melee.ndesu_climb_thrown", "Monter sur le Ndesu : attrapé et projeté (RE4)", kClimbBank, 9, 0, Reaction::BlowOff, 1.0f, 0.0f, false,
      false },
    // The game's own release from a dog's bite (pawn\em\em30\motion\em3001 F0D in his bank F, 180 frames: his kick and his getup; recorded
    // 2026-11-16 with the dog's 0x2C motion 0x5D from the same origin): played from the dog escape's knife out (TickDogKnifeOut; user: "as
    // soon as Chris pulls the knife out, the native release, and the dog its native reaction"), never on a shortcut.
    { "melee.free_dog_release_kick", "Coup de pied au chien (libération du jeu)", 0xF, 0x0D, 0, Reaction::BlowOff, 1.0f, 0.0f, false, false },
    // The stamps' blows at the zombie's own CLIP events (research/re9/clip_dump.py, 2026-11-17: 38, the second 101-113, the head crushed at
// 160 - user: "the heads blow up half a second late" with the feet's nearest approaches).
// RESIDENT EVIL requiem's wall executions (user, 2026-11-17: "add RE9's executions against the walls: a choice RE6 / RE9 / both at
    // random"; tools/re9_wall_pairs.py: Leon's side re4r_leon_grab_moves.lmt 13-24, the zombie's re4_pairs_shared_origin.lmt 27-44, the
    // geometry kRe9WallPairs). The head stamped against the wall (three blows: research/re9/wall_hits.py, his feet nearest its head or
    // chest; the middle one a blow's sound only, SoundOnlyBlowFrame) or the kick into it (its blow; the zombie's "_down" continuation,
    // stunned standing against the wall, else its "_die" one when the blow kills: Re9WallDieSide). "de face": the zombie facing Chris,
    // "mur à gauche / droite": the wall 45 degrees to his left / right.
    { "melee.free_re9_wall_stomp_front", "Exécution contre un mur (RE9) : tête écrasée au pied, de face", kRe4rGrabBank, 13, 3000,
      Reaction::KnockDown, 36.0f / 338.0f, 41.0f / 338.0f, false, true, 158.0f / 338.0f, 163.0f / 338.0f, 258.0f / 338.0f, 0.0f, 27 },
    { "melee.free_re9_wall_stomp_front_left", "Exécution contre un mur (RE9) : tête écrasée au pied, de face, mur à gauche", kRe4rGrabBank,
      14, 3000, Reaction::KnockDown, 36.0f / 428.0f, 41.0f / 428.0f, false, true, 158.0f / 428.0f, 163.0f / 428.0f, 269.0f / 428.0f, 0.0f, 28 },
    { "melee.free_re9_wall_stomp_front_right", "Exécution contre un mur (RE9) : tête écrasée au pied, de face, mur à droite", kRe4rGrabBank,
      15, 3000, Reaction::KnockDown, 36.0f / 351.0f, 41.0f / 351.0f, false, true, 158.0f / 351.0f, 163.0f / 351.0f, 243.0f / 351.0f, 0.0f, 29 },
    { "melee.free_re9_wall_stomp_back", "Exécution contre un mur (RE9) : tête écrasée au pied, de dos", kRe4rGrabBank, 16, 3000,
      Reaction::KnockDown, 36.0f / 338.0f, 41.0f / 338.0f, false, true, 158.0f / 338.0f, 163.0f / 338.0f, 261.0f / 338.0f, 0.0f, 30 },
    { "melee.free_re9_wall_stomp_back_left", "Exécution contre un mur (RE9) : tête écrasée au pied, de dos, mur à gauche", kRe4rGrabBank,
      17, 3000, Reaction::KnockDown, 36.0f / 342.0f, 41.0f / 342.0f, false, true, 158.0f / 342.0f, 163.0f / 342.0f, 283.0f / 342.0f, 0.0f, 31 },
    { "melee.free_re9_wall_stomp_back_right", "Exécution contre un mur (RE9) : tête écrasée au pied, de dos, mur à droite", kRe4rGrabBank,
      18, 3000, Reaction::KnockDown, 36.0f / 441.0f, 41.0f / 441.0f, false, true, 158.0f / 441.0f, 163.0f / 441.0f, 245.0f / 441.0f, 0.0f, 32 },
    { "melee.free_re9_wall_kick_front", "Exécution contre un mur (RE9) : coup de pied dans le mur, de face", kRe4rGrabBank, 19, 300,
      Reaction::KnockDown, 37.0f / 309.0f, 43.0f / 309.0f, false, true, 1.0f, 0.0f, 150.0f / 309.0f, 0.0f, 33 },
    { "melee.free_re9_wall_kick_front_left", "Exécution contre un mur (RE9) : coup de pied dans le mur, de face, mur à gauche", kRe4rGrabBank,
      20, 300, Reaction::KnockDown, 44.0f / 297.0f, 50.0f / 297.0f, false, true, 1.0f, 0.0f, 160.0f / 297.0f, 0.0f, 35 },
    { "melee.free_re9_wall_kick_front_right", "Exécution contre un mur (RE9) : coup de pied dans le mur, de face, mur à droite",
      kRe4rGrabBank, 21, 300, Reaction::KnockDown, 44.0f / 231.0f, 50.0f / 231.0f, false, true, 1.0f, 0.0f, 140.0f / 231.0f, 0.0f, 37 },
    { "melee.free_re9_wall_kick_back", "Exécution contre un mur (RE9) : coup de pied dans le mur, de dos", kRe4rGrabBank, 22, 300,
      Reaction::KnockDown, 45.0f / 294.0f, 51.0f / 294.0f, false, true, 1.0f, 0.0f, 140.0f / 294.0f, 0.0f, 39 },
    { "melee.free_re9_wall_kick_back_left", "Exécution contre un mur (RE9) : coup de pied dans le mur, de dos, mur à gauche", kRe4rGrabBank,
      23, 300, Reaction::KnockDown, 50.0f / 281.0f, 56.0f / 281.0f, false, true, 1.0f, 0.0f, 180.0f / 281.0f, 0.0f, 41 },
    { "melee.free_re9_wall_kick_back_right", "Exécution contre un mur (RE9) : coup de pied dans le mur, de dos, mur à droite", kRe4rGrabBank,
      24, 300, Reaction::KnockDown, 42.0f / 257.0f, 48.0f / 257.0f, false, true, 1.0f, 0.0f, 180.0f / 257.0f, 0.0f, 43 },
    // RESIDENT EVIL requiem's gun finishers (user, 2026-11-17; gun_finisher.cpp starts them from a fire press): the zombie lunges at Leon
    // and is shot in the head - g1110 handgun_head_Shoot_die (handguns, dual pistols too), g1300 Shotgun_head_shot_die_F (the two-handed
    // weapons), g1600 Revolver_head_shot_die_F (magnums: Leon steps round it, it falls, he shoots it on the floor); tools/re9_gun_pairs.py:
    // re4r_leon_grab_moves 25-27, the Majini's sides re4_pairs_shared_origin 51-53, its hips at frame 0 (-27, 108) / (-43, 185) / (-36, 142)
    // cm from Chris (kStandingPairs). No limb hit: the shot at Leon's own shot frame (GunFinisherShotFrame: the zombie's head jolts at 58 /
    // 54 / 70, the two-handed and Revolver10 sound keys 0x75694792 at 54 / 70) kills it, its head blown (Strike).
    { "melee.free_re9_gun_handgun", "Gun Finisher au pistolet (RE9)", kRe4rGrabBank, 25, 1, Reaction::KnockDown, 1.0f, 0.0f, false, true,
      1.0f, 0.0f, 120.0f / 249.0f, 0.0f, 51 },  // cut once his hands are down (user: not Leon's rest pose)
    { "melee.free_re9_gun_two_handed", "Gun Finisher à deux mains (RE9)", kRe4rGrabBank, 26, 1, Reaction::KnockDown, 1.0f, 0.0f, false,
      true, 1.0f, 0.0f, 1.0f, 0.0f, 52 },
    { "melee.free_re9_gun_magnum", "Gun Finisher au magnum (RE9)", kRe4rGrabBank, 27, 1, Reaction::KnockDown, 1.0f, 0.0f, false, true,
      1.0f, 0.0f, 182.0f / 243.0f, 0.0f, 53 },  // cut before Leon's long wait (user)
    // Leon's knife fight against Krauser (RE4 2005, em39; user, 2026-11-18: "his forward roll and his jump kicks against Krauser", two
    // rolls to choose from in play): re4_leon_moves.lmt 0x16 / 0x17 the dive rolls (em39:289 4.6 m, em39:297 5.8 m), 0x18 the jump kick
    // (em39:288, the QTE's counter: the leg out flat over its frames 18-26 of 58).
    { "melee.free_leon_dodge_laser", "Plongée des lasers de Leon (RE4)", kRe4LeonBank, 0x16, 0, Reaction::BlowOff, 1.0f, 0.0f, false,
      false },  // the island laser room's first QTE (St3 r318:046, its slow motion sped up: a dive, the hands down, a front flip, crouched)
    { "melee.free_leon_dodge_roll_b", "Roulade avant de Leon (RE4)", kRe4LeonBank, 0x17, 0, Reaction::BlowOff, 1.0f, 0.0f, false,
      false, 1.0f, 0.0f, 0.78f },  // cut once he stands (frame 76 of 97; user, 2026-11-19: "cut his wait standing at the end")
    // The jump kick: em39:277 (72 frames: airborne, the foot 1.5 m high around frame 15, landed on the ground 20-33, up from 41; user,
    // 2026-11-19: 288 was his climb back onto the platform).
    // The laser room's other motions of Leon (St3 r318), to find its first QTE's front flip (user, 2026-11-19): re4_leon_moves 0x1D-0x20.
    // The laser room's wall run (St3 r318:077; user, 2026-11-19: "if the character is near a wall, Leon's dodges play the wall run").
    { "melee.free_leon_dodge_wall_run", "Course murale de Leon (RE4)", kRe4LeonBank, 0x1E, 0, Reaction::BlowOff, 1.0f, 0.0f, false, false },
    // Against a wall right in front: his last step only, up the wall almost in place (tools/re4_build_moves.py). Not in the table: played
    // by "Esquives de Leon : course murale près d'un mur" (LeonWallRunMove).
    { "melee.free_leon_dodge_wall_run_near", "Course murale de Leon, collé au mur (RE4)", kRe4LeonBank, 0x21, 0, Reaction::BlowOff, 1.0f,
      0.0f, false, false },
    { "melee.free_leon_jump_kick", "Coup de pied sauté de Leon (RE4)", kRe4LeonBank, 0x18, 300, Reaction::BlowOff, 0.13f, 0.26f },
    // HUNK's kick of RE4's Mercenaries on a kneeling enemy (Em\pl06 entry 33, his own archive; re4_leon_moves.lmt 0x19), the window of
    // Leon's own kneeling kick to start with.
    { "melee.free_hunk_kick", "Coup de pied de HUNK (RE4)", kRe4LeonBank, 0x19, 300, Reaction::BlowOff, 0.26f, 0.40f },
    // Krauser's of RE4's Mercenaries (user, 2026-11-18), read from the game's memory (tools/re4_build_moves.py): his double kick (0x1A, 74
    // frames: the first kick out at about 20, the second flat at about 33) and his knee kick (0x1B, 56 frames: the decompilation's hits
    // at frames 18 and 36).
    { "melee.free_krauser_double_kick", "Double coup de pied de Krauser (RE4)", kRe4LeonBank, 0x1A, 300, Reaction::BlowOff, 0.23f, 0.31f,
      false, true, 0.41f, 0.49f },
    { "melee.free_krauser_knee", "Coup de genou de Krauser (RE4)", kRe4LeonBank, 0x1B, 300, Reaction::BlowOff, 0.29f, 0.37f, false, true,
      0.61f, 0.69f },
    // RE4 Remake's knife decapitations (user, 2026-11-19: the knife Finishers front / back and their kneeling variants, recorded live in RE4
    // remake - research/re4r_anims/live/NOTES.md - and the knife Ground on an enemy face down / face up, "the four of each, played by where
    // Chris stands", in place of RE6's): tools/re4r_knife_pairs.py, Leon's sides re4r_leon_grab_moves 40-51 (chc0_jack_pl_0th_com), the
    // Ganado's re4_pairs_shared_origin 70-92 (chc0_grapple_0th_com). Lethal at the blade's first contact with its neck
    // (research/re4r_anims/live/knife_contact.py). Played with the knife in hand on a Majini (KnifeFinisherMove / KnifeGroundMove).
    { "melee.free_leon_r_decap_front", "Finisher de face au couteau (RE4 Remake)", kRe4rGrabBank, 40, 30000, Reaction::KnockDown,
      40.0f / 175.0f, 46.0f / 175.0f, false, true, 1.0f, 0.0f, 115.0f / 175.0f, 0.0f, 70 },  // cut before Leon's wait (user, 2026-11-19)
    { "melee.free_leon_r_decap_back", "Finisher de dos au couteau (RE4 Remake)", kRe4rGrabBank, 41, 30000, Reaction::KnockDown,
      47.0f / 239.0f, 53.0f / 239.0f, false, true, 1.0f, 0.0f, 142.0f / 239.0f, 0.0f, 72 },  // (his knife back in his hold at 114)
    { "melee.free_leon_r_decap_front_kneel", "Finisher de face au couteau, ennemi à genoux (RE4 Remake)", kRe4rGrabBank, 42, 30000,
      Reaction::KnockDown, 30.0f / 152.0f, 36.0f / 152.0f, false, true, 1.0f, 0.0f, 105.0f / 152.0f, 0.0f, 74 },
    { "melee.free_leon_r_decap_back_kneel", "Finisher de dos au couteau, ennemi à genoux (RE4 Remake)", kRe4rGrabBank, 43, 30000,
      Reaction::KnockDown, 51.0f / 206.0f, 57.0f / 206.0f, false, true, 1.0f, 0.0f, 166.0f / 206.0f, 0.0f, 76 },  // (knife back at 162)
    // The knife Ground's one row (user, 2026-11-19: "group every knife Ground into one option: they only depend on the enemy's position,
    // it is always the same move, so I set their damage, critical... once, and a shortcut plays the right one by the position"): the free
    // melee table's line for the eight below (their tuning is its: melee_tuning.cpp SharedTuningId), its shortcut playing the variant
    // Re4rGroundFor picks on the nearest lying Majini. Its own data (the first variant's) is never played.
    { "melee.free_leon_r_decap_ground", "Ground au couteau (RE4 Remake)", kRe4rGrabBank, 44, 30000, Reaction::KnockDown,
      40.0f / 191.0f, 46.0f / 191.0f, false, true, 1.0f, 0.0f, 1.0f, 0.0f, 78 },
    { "melee.free_leon_r_decap_down_feet", "Ground au couteau, ennemi sur le ventre, depuis ses pieds (RE4 Remake)", kRe4rGrabBank, 44,
      30000, Reaction::KnockDown, 40.0f / 191.0f, 46.0f / 191.0f, false, true, 1.0f, 0.0f, 1.0f, 0.0f, 78 },
    { "melee.free_leon_r_decap_down_hips", "Ground au couteau, ennemi sur le ventre, près de son bassin (RE4 Remake)", kRe4rGrabBank, 45,
      30000, Reaction::KnockDown, 40.0f / 191.0f, 46.0f / 191.0f, false, true, 1.0f, 0.0f, 1.0f, 0.0f, 80 },
    { "melee.free_leon_r_decap_down_head", "Ground au couteau, ennemi sur le ventre, depuis sa tête (RE4 Remake)", kRe4rGrabBank, 46,
      30000, Reaction::KnockDown, 30.0f / 156.0f, 36.0f / 156.0f, false, true, 1.0f, 0.0f, 1.0f, 0.0f, 82 },
    { "melee.free_leon_r_decap_down_head_near", "Ground au couteau, ennemi sur le ventre, près de sa tête (RE4 Remake)", kRe4rGrabBank,
      47, 30000, Reaction::KnockDown, 30.0f / 156.0f, 36.0f / 156.0f, false, true, 1.0f, 0.0f, 1.0f, 0.0f, 84 },
    { "melee.free_leon_r_decap_up_feet", "Ground au couteau, ennemi sur le dos, depuis ses pieds (RE4 Remake)", kRe4rGrabBank, 48, 30000,
      Reaction::KnockDown, 39.0f / 191.0f, 45.0f / 191.0f, false, true, 1.0f, 0.0f, 1.0f, 0.0f, 86 },
    { "melee.free_leon_r_decap_up_hips", "Ground au couteau, ennemi sur le dos, près de son bassin (RE4 Remake)", kRe4rGrabBank, 49,
      30000, Reaction::KnockDown, 39.0f / 191.0f, 45.0f / 191.0f, false, true, 1.0f, 0.0f, 1.0f, 0.0f, 88 },
    { "melee.free_leon_r_decap_up_head", "Ground au couteau, ennemi sur le dos, depuis sa tête (RE4 Remake)", kRe4rGrabBank, 50, 30000,
      Reaction::KnockDown, 31.0f / 156.0f, 37.0f / 156.0f, false, true, 1.0f, 0.0f, 1.0f, 0.0f, 90 },
    { "melee.free_leon_r_decap_up_head_near", "Ground au couteau, ennemi sur le dos, près de sa tête (RE4 Remake)", kRe4rGrabBank, 51,
      30000, Reaction::KnockDown, 38.0f / 156.0f, 44.0f / 156.0f, false, true, 1.0f, 0.0f, 1.0f, 0.0f, 92 },
    // RE6's knife quick shot (user, 2026-11-18: "the knife quick shots play the Hydra's motion; in RE6 the knife quick shot was a dash of
    // Chris forward with two successive blows"): KnB CC (re6_melee 143, 88 frames, 2.26 m forward; research/re6_knife_qs/scan.py), its two
    // slashes where the right hand is fastest (frames 12-21 and 35-45). Played by the RE6 quick shot with a knife in hand (quick_knife.cpp).
    { "melee.free_re6_chris_knife_quick_shot", "Tir rapide au couteau de Chris (RE6)", kRe6MeleeBank, 143, 150, Reaction::Re6Light,
      12.0f / 88.0f, 21.0f / 88.0f, false, true, 35.0f / 88.0f, 45.0f / 88.0f },
    // Its backward version (user, 2026-11-19: "there were two versions, forward and backward: strafing backwards"): KnB CE (re6_melee 144,
    // 81 frames, 1.90 m back), its slashes at frames 17-24 and 31-38 (research/re6_knife_qs/hand_speed.py).
    { "melee.free_re6_chris_knife_quick_shot_back", "Tir rapide au couteau de Chris vers l'arrière (RE6)", kRe6MeleeBank, 144, 150,
      Reaction::Re6Light, 17.0f / 81.0f, 24.0f / 81.0f, false, true, 31.0f / 81.0f, 38.0f / 81.0f },
    // RESIDENT EVIL requiem's axe counters (user, 2026-11-19: "the axe counters only on the Majini, the other enemies back up to the knife
    // counter; in RE9 the counter changes with the attacking arm, right or left, and instead of a random prompt it opens a finisher; leave
    // the Majini in the RE9 zombie's waiting pose"): tools/re9_axe_pairs.py, g1171 left_hand_just_parry_down_F / g1172 right_hand_...
    // (Leon re4r_leon_grab_moves 74 / 75, the zombie's side re4_pairs_shared_origin 138 / 140: knocked to its knees). The blow where its
    // head moves fastest (65 / 67 of 320); then held on its knees with the Finisher prompt (TickThrown, as RE9's pinned survivor).
    // Their one row (user, 2026-11-19: "as the wall executions were grouped, the three axe counters must be grouped: the animation depends
    // on the context, the damage, the critical and the rest are the same"): the free melee table's line for the three below (their tuning is
    // its: melee_tuning.cpp SharedTuningId), its shortcut playing the one AxeCounterMove picks on the nearest Majini.
    { "melee.free_re9_axe_parry", "Contre à la hache (RE9)", kRe4rGrabBank, 75, 100, Reaction::KnockDown,
      64.0f / 320.0f, 72.0f / 320.0f, false, true, 1.0f, 0.0f, 90.0f / 320.0f, 0.0f, 140 },
    { "melee.free_re9_axe_parry_left", "Contre à la hache, attaque du bras gauche (RE9)", kRe4rGrabBank, 74, 100, Reaction::KnockDown,
      62.0f / 320.0f, 70.0f / 320.0f, false, true, 1.0f, 0.0f, 90.0f / 320.0f, 0.0f, 138 },  // free at 90 (user: "Chris stays stuck")
    { "melee.free_re9_axe_parry_right", "Contre à la hache, attaque du bras droit (RE9)", kRe4rGrabBank, 75, 100, Reaction::KnockDown,
      64.0f / 320.0f, 72.0f / 320.0f, false, true, 1.0f, 0.0f, 90.0f / 320.0f, 0.0f, 140 },
    // Against a long weapon (user, 2026-11-19: "for the enemies with a long weapon RE9 has its own counter, ending with a kick instead of
    // an axe blow"): g1170 (Leon 73, the zombie 136: kicked down to its knees). Its kick lands at 82-90 of 321 (the zombie's hips thrown
    // back), Chris free at 125, the zombie held from 170 (it settles until then).
    { "melee.free_re9_axe_parry_long", "Contre à la hache, arme longue (RE9)", kRe4rGrabBank, 73, 100, Reaction::KnockDown,
      82.0f / 321.0f, 90.0f / 321.0f, false, true, 1.0f, 0.0f, 125.0f / 321.0f, 0.0f, 136 },
    // RE9's axe moves in place of the knife's with one of RE9's axes (user, 2026-11-19: "replace every knife animation of RE4 and RE6 by
    // RE9's when the axe is in hand"; tools/re9_axe_pairs.py; their windows at the blow - a swing of Leon's right hand with the zombie's head
    // thrown -, Chris free once his joints are still):
    // - the Finishers (KnifeFinisherMove; user: "front and back, standing and kneeling, as in RE4 the finisher uses other animations when the
    //   enemy kneels or is against the wall, or the character in front or behind"; "the standing finishers are the wall finishers"; "the
    //   kneeling ones are those after an axe counter"): standing Axe_Wall_Down (g1010-1012 front, g1015-1017 back), kneeling
    //   Axe_kneeling_down (g1000-1002, g1005-1007); four rows of the free melee table, each with three variants by the side player 1 stands
    //   on round the Majini (AxeFinisherFor);
    // - the Grounds (KnifeGroundMove, Re4rGroundFor: the variant asking player 1 the shortest way): face up g1020-1023, face down g1030-1033,
    //   one row;
    // - the Leg Back (KnifeLegBackMove; user: "only the sneak kill where he grabs its head with his hands and throws it down before finishing
    //   it with the axe"): Axe00_Sneak_Kill_Back_VerB g1053;
    // Their kills in two blows (user, 2026-11-19: "in RE9, if the enemy dies, its head always blows up when Leon pulls the axe out of it"):
    // the chop (first window) hurts nothing yet, the pull-out (second window: the next swing of his hand) gives the damage, the head blown
    // when it kills (AxeTwoStageMove).
    // - the grab escapes (TickKnifeEscapeMove; user, 2026-11-19: "the one where Leon pushes it away with the axe, not bare-handed"): the
    //   bite's wp4000 (axe) escapes, g0002 damage_bite_wp4000_escape c08 (pushed 3.5 m away, standing) / c09 (an axe blow knocks it down on
    //   its back), one row, A or B in turn.
    { "melee.free_re9_axe_fin_front", "Finisher de face à la hache (RE9)", kRe4rGrabBank, 88, 30000, Reaction::KnockDown,
      44.0f / 378.0f, 51.0f / 378.0f, false, true, 94.0f / 378.0f, 100.0f / 378.0f, 356.0f / 378.0f, 0.0f, 166 },
    { "melee.free_re9_axe_fin_front_c", "Finisher de face à la hache (RE9), joueur en face", kRe4rGrabBank, 88, 30000, Reaction::KnockDown,
      44.0f / 378.0f, 51.0f / 378.0f, false, true, 94.0f / 378.0f, 100.0f / 378.0f, 356.0f / 378.0f, 0.0f, 166 },
    { "melee.free_re9_axe_fin_front_l", "Finisher de face à la hache (RE9), joueur à sa gauche", kRe4rGrabBank, 89, 30000, Reaction::KnockDown,
      53.0f / 351.0f, 60.0f / 351.0f, false, true, 99.0f / 351.0f, 105.0f / 351.0f, 289.0f / 351.0f, 0.0f, 168 },
    { "melee.free_re9_axe_fin_front_r", "Finisher de face à la hache (RE9), joueur à sa droite", kRe4rGrabBank, 90, 30000, Reaction::KnockDown,
      48.0f / 271.0f, 55.0f / 271.0f, false, true, 96.0f / 271.0f, 102.0f / 271.0f, 265.0f / 271.0f, 0.0f, 170 },
    { "melee.free_re9_axe_fin_back", "Finisher de dos à la hache (RE9)", kRe4rGrabBank, 91, 30000, Reaction::KnockDown,
      39.0f / 337.0f, 46.0f / 337.0f, false, true, 94.0f / 337.0f, 100.0f / 337.0f, 292.0f / 337.0f, 0.0f, 172 },
    { "melee.free_re9_axe_fin_back_c", "Finisher de dos à la hache (RE9), joueur en face", kRe4rGrabBank, 91, 30000, Reaction::KnockDown,
      39.0f / 337.0f, 46.0f / 337.0f, false, true, 94.0f / 337.0f, 100.0f / 337.0f, 292.0f / 337.0f, 0.0f, 172 },
    { "melee.free_re9_axe_fin_back_l", "Finisher de dos à la hache (RE9), joueur à sa gauche", kRe4rGrabBank, 92, 30000, Reaction::KnockDown,
      50.0f / 350.0f, 57.0f / 350.0f, false, true, 114.0f / 350.0f, 120.0f / 350.0f, 295.0f / 350.0f, 0.0f, 174 },
    { "melee.free_re9_axe_fin_back_r", "Finisher de dos à la hache (RE9), joueur à sa droite", kRe4rGrabBank, 93, 30000, Reaction::KnockDown,
      50.0f / 337.0f, 57.0f / 337.0f, false, true, 119.0f / 337.0f, 125.0f / 337.0f, 321.0f / 337.0f, 0.0f, 176 },
    { "melee.free_re9_axe_fin_front_kneel", "Finisher de face, ennemi à genoux à la hache (RE9)", kRe4rGrabBank, 52, 30000, Reaction::KnockDown,
      50.0f / 406.0f, 56.0f / 406.0f, false, true, 117.0f / 406.0f, 123.0f / 406.0f, 365.0f / 406.0f, 0.0f, 94 },
    { "melee.free_re9_axe_fin_front_kneel_c", "Finisher de face, ennemi à genoux à la hache (RE9), joueur en face", kRe4rGrabBank, 52, 30000, Reaction::KnockDown,
      50.0f / 406.0f, 56.0f / 406.0f, false, true, 117.0f / 406.0f, 123.0f / 406.0f, 365.0f / 406.0f, 0.0f, 94 },
    { "melee.free_re9_axe_fin_front_kneel_l", "Finisher de face, ennemi à genoux à la hache (RE9), joueur à sa gauche", kRe4rGrabBank, 53, 30000, Reaction::KnockDown,
      50.0f / 331.0f, 56.0f / 331.0f, false, true, 115.0f / 331.0f, 121.0f / 331.0f, 316.0f / 331.0f, 0.0f, 96 },
    { "melee.free_re9_axe_fin_front_kneel_r", "Finisher de face, ennemi à genoux à la hache (RE9), joueur à sa droite", kRe4rGrabBank, 54, 30000, Reaction::KnockDown,
      46.0f / 355.0f, 53.0f / 355.0f, false, true, 101.0f / 355.0f, 107.0f / 355.0f, 340.0f / 355.0f, 0.0f, 98 },
    { "melee.free_re9_axe_fin_back_kneel", "Finisher de dos, ennemi à genoux à la hache (RE9)", kRe4rGrabBank, 55, 30000, Reaction::KnockDown,
      51.0f / 399.0f, 56.0f / 399.0f, false, true, 150.0f / 399.0f, 156.0f / 399.0f, 327.0f / 399.0f, 0.0f, 100 },
    { "melee.free_re9_axe_fin_back_kneel_c", "Finisher de dos, ennemi à genoux à la hache (RE9), joueur en face", kRe4rGrabBank, 55, 30000, Reaction::KnockDown,
      51.0f / 399.0f, 56.0f / 399.0f, false, true, 150.0f / 399.0f, 156.0f / 399.0f, 327.0f / 399.0f, 0.0f, 100 },
    { "melee.free_re9_axe_fin_back_kneel_l", "Finisher de dos, ennemi à genoux à la hache (RE9), joueur à sa gauche", kRe4rGrabBank, 56, 30000, Reaction::KnockDown,
      45.0f / 299.0f, 51.0f / 299.0f, false, true, 124.0f / 299.0f, 130.0f / 299.0f, 266.0f / 299.0f, 0.0f, 102 },
    { "melee.free_re9_axe_fin_back_kneel_r", "Finisher de dos, ennemi à genoux à la hache (RE9), joueur à sa droite", kRe4rGrabBank, 57, 30000, Reaction::KnockDown,
      49.0f / 338.0f, 55.0f / 338.0f, false, true, 124.0f / 338.0f, 130.0f / 338.0f, 274.0f / 338.0f, 0.0f, 104 },
    { "melee.free_re9_axe_ground", "Ground à la hache (RE9)", kRe4rGrabBank, 64, 30000, Reaction::KnockDown,
      60.0f / 416.0f, 67.0f / 416.0f, false, true, 123.0f / 416.0f, 129.0f / 416.0f, 397.0f / 416.0f, 0.0f, 118 },
    { "melee.free_re9_axe_ground_up_feet", "Ground à la hache, ennemi sur le dos, depuis ses pieds (RE9)", kRe4rGrabBank, 64, 30000, Reaction::KnockDown,
      60.0f / 416.0f, 67.0f / 416.0f, false, true, 123.0f / 416.0f, 129.0f / 416.0f, 397.0f / 416.0f, 0.0f, 118 },
    { "melee.free_re9_axe_ground_up_head", "Ground à la hache, ennemi sur le dos, depuis sa tête (RE9)", kRe4rGrabBank, 65, 30000, Reaction::KnockDown,
      51.0f / 445.0f, 58.0f / 445.0f, false, true, 112.0f / 445.0f, 118.0f / 445.0f, 357.0f / 445.0f, 0.0f, 120 },
    { "melee.free_re9_axe_ground_up_left", "Ground à la hache, ennemi sur le dos, à sa gauche (RE9)", kRe4rGrabBank, 66, 30000, Reaction::KnockDown,
      51.0f / 346.0f, 58.0f / 346.0f, false, true, 119.0f / 346.0f, 125.0f / 346.0f, 295.0f / 346.0f, 0.0f, 122 },
    { "melee.free_re9_axe_ground_up_right", "Ground à la hache, ennemi sur le dos, à sa droite (RE9)", kRe4rGrabBank, 67, 30000, Reaction::KnockDown,
      46.0f / 317.0f, 53.0f / 317.0f, false, true, 116.0f / 317.0f, 122.0f / 317.0f, 283.0f / 317.0f, 0.0f, 124 },
    { "melee.free_re9_axe_ground_down_feet", "Ground à la hache, ennemi sur le ventre, depuis ses pieds (RE9)", kRe4rGrabBank, 68, 30000, Reaction::KnockDown,
      52.0f / 316.0f, 59.0f / 316.0f, false, true, 124.0f / 316.0f, 130.0f / 316.0f, 286.0f / 316.0f, 0.0f, 126 },
    { "melee.free_re9_axe_ground_down_head", "Ground à la hache, ennemi sur le ventre, depuis sa tête (RE9)", kRe4rGrabBank, 69, 30000, Reaction::KnockDown,
      52.0f / 385.0f, 59.0f / 385.0f, false, true, 115.0f / 385.0f, 121.0f / 385.0f, 329.0f / 385.0f, 0.0f, 128 },
    { "melee.free_re9_axe_ground_down_left", "Ground à la hache, ennemi sur le ventre, à sa gauche (RE9)", kRe4rGrabBank, 70, 30000, Reaction::KnockDown,
      47.0f / 337.0f, 54.0f / 337.0f, false, true, 109.0f / 337.0f, 115.0f / 337.0f, 280.0f / 337.0f, 0.0f, 130 },
    { "melee.free_re9_axe_ground_down_right", "Ground à la hache, ennemi sur le ventre, à sa droite (RE9)", kRe4rGrabBank, 71, 30000, Reaction::KnockDown,
      46.0f / 331.0f, 53.0f / 331.0f, false, true, 101.0f / 331.0f, 107.0f / 331.0f, 256.0f / 331.0f, 0.0f, 132 },
    { "melee.free_re9_axe_leg_back", "Leg Back à la hache (RE9)", kRe4rGrabBank, 85, 30000, Reaction::KnockDown,
      151.0f / 588.0f, 158.0f / 588.0f, false, true, 198.0f / 588.0f, 204.0f / 588.0f, 408.0f / 588.0f, 0.0f, 160 },
    { "melee.free_re9_axe_escape", "Désaisie à la hache (RE9)", kRe4rGrabBank, 76, 50, Reaction::KnockDown,
      40.0f / 141.0f, 47.0f / 141.0f, false, true, 1.0f, 0.0f, 138.0f / 141.0f, 0.0f, 142 },
    { "melee.free_re9_axe_escape_a", "Désaisie à la hache A (RE9)", kRe4rGrabBank, 76, 50, Reaction::KnockDown,
      40.0f / 141.0f, 47.0f / 141.0f, false, true, 1.0f, 0.0f, 138.0f / 141.0f, 0.0f, 142 },
    { "melee.free_re9_axe_escape_b", "Désaisie à la hache B (RE9)", kRe4rGrabBank, 78, 50, Reaction::KnockDown,
      79.0f / 231.0f, 86.0f / 231.0f, false, true, 1.0f, 0.0f, 228.0f / 231.0f, 0.0f, 146 },
    // Leon's kicks of RESIDENT EVIL requiem and RE4 remake (user, 2026-11-27: "not each RE9 blow on its own: one line Leon's blow (head
    // stagger), one Leon's blow (leg stagger), randomising every animation that comes out on a head hit and those on a leg hit"; "the same
    // with RE4 remake"; "in the melee swap I can swap the head flash with Leon's head blow and get several random animations"; nothing
    // replaced unless chosen in the melee swap): DataDir motions re9_leon_moves.lmt (kRe9Bank). Each group's first line is its table row (its
    // tuning: melee_tuning.cpp SharedTuningId) and its "_<n>" variants are picked with it at random (RandomKickVariant). The groups wait for
    // the user's sorting from the tests: RE9's ch0100_Attack 0040-0043 Strong_L / R on the head, 0044-0047 Lo_L / R on the legs; RE4
    // remake's cha0_general fatal kicks VerA / VerB (and their _02 / _03) on the head, VerC / VerD (the lowest) on the legs. Windows: the
    // kicking foot (its target 19 / 23) over half its rise. Their ends (user, 2026-11-27: "RE9's kicks still have a lot of waiting at the end:
    // cut them as soon as the character stops"): the body (joint ids 1-23, FK on pl0000) under 2 cm a frame for 6 frames after the blow
    // (the stairs kicks 0 / 1: 1.5 cm, a pause between their steps), scratchpad kick_stop.py.
    { "melee.free_re9_kick_head", "Coup de Leon (RE9) : ennemi étourdi à la tête", kRe9Bank, 2, 300, Reaction::BlowOff,
      20.0f / 139.0f, 38.0f / 139.0f, false, true, 1.0f, 0.0f, 99.0f / 139.0f },
    { "melee.free_re9_kick_head_2", "Coup de Leon (RE9) : ennemi étourdi à la tête (2)", kRe9Bank, 3, 300, Reaction::BlowOff,
      21.0f / 165.0f, 38.0f / 165.0f, false, true, 1.0f, 0.0f, 97.0f / 165.0f },
    { "melee.free_re9_kick_head_3", "Coup de Leon (RE9) : ennemi étourdi à la tête (3)", kRe9Bank, 4, 300, Reaction::BlowOff,
      21.0f / 145.0f, 39.0f / 145.0f, false, true, 1.0f, 0.0f, 111.0f / 145.0f },
    { "melee.free_re9_kick_head_4", "Coup de Leon (RE9) : ennemi étourdi à la tête (4)", kRe9Bank, 5, 300, Reaction::BlowOff,
      20.0f / 118.0f, 37.0f / 118.0f, false, true, 1.0f, 0.0f, 80.0f / 118.0f },
    { "melee.free_re9_kick_leg", "Coup de Leon (RE9) : ennemi étourdi aux jambes", kRe9Bank, 6, 300, Reaction::KnockDown,
      21.0f / 127.0f, 47.0f / 127.0f, false, true, 1.0f, 0.0f, 63.0f / 127.0f },
    { "melee.free_re9_kick_leg_2", "Coup de Leon (RE9) : ennemi étourdi aux jambes (2)", kRe9Bank, 7, 300, Reaction::KnockDown,
      15.0f / 150.0f, 30.0f / 150.0f, false, true, 1.0f, 0.0f, 77.0f / 150.0f },
    { "melee.free_re9_kick_leg_3", "Coup de Leon (RE9) : ennemi étourdi aux jambes (3)", kRe9Bank, 8, 300, Reaction::KnockDown,
      17.0f / 127.0f, 41.0f / 127.0f, false, true, 1.0f, 0.0f, 79.0f / 127.0f },
    { "melee.free_re9_kick_leg_4", "Coup de Leon (RE9) : ennemi étourdi aux jambes (4)", kRe9Bank, 9, 300, Reaction::KnockDown,
      27.0f / 145.0f, 46.0f / 145.0f, false, true, 1.0f, 0.0f, 104.0f / 145.0f },
    // RE4 remake's, sorted by the user from the test (2026-11-27: "3, 7 and 8 are RE4's kicks for kneeling enemies, the others kicks on a
    // head stagger"): the head 0900 / 0901 / 0903 / 0904 / 0905, the legs 0902 / 0906 / 0907 (slots 17-24 = the test's 1-8).
    // RE4 Remake's fatal kicks start ~3 m away: 1 m of steps then a 2 m run-up (user, 2026-11-29: "they start with a few steps to come
    // near; in RE5 we attack from close: cut the steps"): each from the frame 80-90 cm of root travel before its blow (its begin).
    // The three spinning ones (their hips turn 200-250 degrees: head 2 / 3, legs) from just before the spin, its last step kept (user,
    // 2026-11-29: "the spinning kicks are cut too much, Leon needs his last step to turn, otherwise it snaps").
    { "melee.free_leon_r_kick_head", "Coup de Leon (RE4 Remake) : ennemi étourdi à la tête", kRe9Bank, 17, 300, Reaction::BlowOff,
      56.0f / 138.0f, 70.0f / 138.0f, false, true, 1.0f, 0.0f, 1.0f, 42.0f },
    { "melee.free_leon_r_kick_head_2", "Coup de Leon (RE4 Remake) : ennemi étourdi à la tête (2)", kRe9Bank, 18, 300, Reaction::BlowOff,
      54.0f / 146.0f, 68.0f / 146.0f, false, true, 1.0f, 0.0f, 1.0f, 26.0f },
    { "melee.free_leon_r_kick_head_3", "Coup de Leon (RE4 Remake) : ennemi étourdi à la tête (3)", kRe9Bank, 20, 300, Reaction::BlowOff,
      51.0f / 136.0f, 69.0f / 136.0f, false, true, 1.0f, 0.0f, 1.0f, 22.0f },
    { "melee.free_leon_r_kick_head_4", "Coup de Leon (RE4 Remake) : ennemi étourdi à la tête (4)", kRe9Bank, 21, 300, Reaction::BlowOff,
      53.0f / 138.0f, 68.0f / 138.0f, false, true, 1.0f, 0.0f, 1.0f, 40.0f },
    { "melee.free_leon_r_kick_head_5", "Coup de Leon (RE4 Remake) : ennemi étourdi à la tête (5)", kRe9Bank, 22, 300, Reaction::BlowOff,
      52.0f / 138.0f, 67.0f / 138.0f, false, true, 1.0f, 0.0f, 1.0f, 40.0f },
    { "melee.free_leon_r_kick_leg_2", "Coup de Leon (RE4 Remake) : ennemi étourdi aux jambes (2)", kRe9Bank, 23, 300, Reaction::KnockDown,
      48.0f / 136.0f, 83.0f / 136.0f, false, true, 1.0f, 0.0f, 1.0f, 36.0f },
    { "melee.free_leon_r_kick_leg", "Coup de Leon (RE4 Remake) : ennemi étourdi aux jambes", kRe9Bank, 19, 300, Reaction::KnockDown,
      50.0f / 136.0f, 80.0f / 136.0f, false, true, 1.0f, 0.0f, 1.0f, 26.0f },
    { "melee.free_leon_r_kick_leg_3", "Coup de Leon (RE4 Remake) : ennemi étourdi aux jambes (3)", kRe9Bank, 24, 300, Reaction::KnockDown,
      53.0f / 136.0f, 83.0f / 136.0f, false, true, 1.0f, 0.0f, 1.0f, 40.0f },
    // The tests' move (user, 2026-11-27: "three test sliders: RE9's kicks, RE4's, RE9's animations; I tell you which are the head and the
    // legs, the quick shots, the close-range ones and the draws"): re9_leon_moves.lmt's g_re9TestIndex played in place, no hit.
    { "melee.test_re9_anim", "Test : animation de Leon (RE9 / RE4 Remake)", kRe9Bank, 0xFFFF, 0, Reaction::BlowOff, 1.0f, 0.0f, false, false },
    // Sorted by the user from the test (2026-11-27: "RE9's 1, 2, 7 to 10 are the kneeling blows, 3 to 6 the standing ones; 11 and 12 can join
    // the RE6 free melee's sprint attacks, but 12 is not good - Chris goes into the floor; everything above 12 breaks crates, no enemy melee"):
    // the leg row's two more (ch0100_Attack 0030 / 0031 Stairs_Kick_Up / Down), the dash kick A (0048) as a sprint attack.
    { "melee.free_re9_kick_leg_5", "Coup de Leon (RE9) : ennemi étourdi aux jambes (5)", kRe9Bank, 0, 300, Reaction::KnockDown,
      18.0f / 174.0f, 42.0f / 174.0f, false, true, 1.0f, 0.0f, 128.0f / 174.0f },
    { "melee.free_re9_kick_leg_6", "Coup de Leon (RE9) : ennemi étourdi aux jambes (6)", kRe9Bank, 1, 300, Reaction::KnockDown,
      12.0f / 209.0f, 40.0f / 209.0f, false, true, 1.0f, 0.0f, 128.0f / 209.0f },
    { "melee.free_re9_dash_kick", "Coup de pied en course de Leon (RE9)", kRe9Bank, 10, 300, Reaction::Re6Sprint, 15.0f / 215.0f,
      36.0f / 215.0f, false, false, 1.0f, 0.0f, 114.0f / 215.0f },
    // RE4 remake's n° 6 (0905 fatal_VerD, its lowest) on both (user, 2026-11-27: "the 6, make it play on both, kneeling or the head").
    { "melee.free_leon_r_kick_leg_4", "Coup de Leon (RE4 Remake) : ennemi étourdi aux jambes (4)", kRe9Bank, 22, 300, Reaction::KnockDown,
      52.0f / 138.0f, 67.0f / 138.0f, false, true, 1.0f, 0.0f, 1.0f, 40.0f },
    // Chris's mixes (user, 2026-11-27: "a mix of blows for Chris from attacks we know, a Chris head blow and a Chris leg blow, random too:
    // the head - Chris's head flash, Chris's RE6 Arm Front, Josh's head flash, Chris's Arm Front, the first blow of the series against
    // Wesker; the legs - Chris's Leg Front, Josh's Arm Front, Krauser's knee, Chris's Arm Back, Chris's Help cut without the hand's
    // movement"): the game's moves played as trainer moves from the characters' action lists (the melee table's slots: Chris STRAIGHT 0x12,
    // HOOK 0x0A, UPPER 0x0B, KICK 0x11, BREAK OFF 0x0C; Josh OVERHAND HOOK 0x12, REVERSE KNUCKLE 0x0A), the others copies of their lines.
    // Windows: the striking limb's fastest frame (FK on pl0000, scratchpad chris_blows.py). The Help ends at frame 80, as "Pas de main
    // secouée après un coup de poing" cuts it (kHandShakeCuts: the shake from ~82; user, 2026-11-27: "we validated it with the hand's
    // movement cut, it is a trainer option") - played from bank 8 here, that option's tick (motion 0x10C) does not see it.
    { "melee.free_chris_mix_head", "Coup de Chris : ennemi étourdi à la tête", kChrisListBank, 0x12, 300, Reaction::BlowOff,
      40.0f / 110.0f, 52.0f / 110.0f },
    { "melee.free_chris_mix_head_2", "Coup de Chris : ennemi étourdi à la tête (Arm Front RE6)", kRe6MeleeBank, 34, 300, Reaction::BlowOff,
      0.304f, 0.400f },
    { "melee.free_chris_mix_head_3", "Coup de Chris : ennemi étourdi à la tête (Head Flash de Josh)", kJoshListBank, 0x12, 300,
      Reaction::BlowOff, 33.0f / 120.0f, 42.0f / 120.0f },
    // His Arm Front (HOOK) with the leg staggers (user, 2026-12-01: "move Chris's Arm Front to the leg blows").
    { "melee.free_chris_mix_leg_6", "Coup de Chris : ennemi étourdi aux jambes (Arm Front)", kChrisListBank, 0x0A, 300, Reaction::BlowOff,
      29.0f / 86.0f, 38.0f / 86.0f },
    // Wesker's Arm Front (his PALM HOOK, pl03action 0x0A, 96 frames: the right palm fastest at 37) with the head staggers (user, 2026-12-01:
    // "in its place Wesker's Arm Front"; the Wesker combo's first blow, the leg row's sixth here before, taken out of the mixes).
    { "melee.free_chris_mix_head_4", "Coup de Chris : ennemi étourdi à la tête (Arm Front de Wesker)", kWeskerListBank, 0x0A, 300,
      Reaction::BlowOff, 33.0f / 96.0f, 44.0f / 96.0f },
    { "melee.free_chris_mix_leg", "Coup de Chris : ennemi étourdi aux jambes", kChrisListBank, 0x0B, 300, Reaction::BlowOff,
      28.0f / 85.0f, 36.0f / 85.0f },
    { "melee.free_chris_mix_leg_2", "Coup de Chris : ennemi étourdi aux jambes (Arm Front de Josh)", kJoshListBank, 0x0A, 300,
      Reaction::BlowOff, 29.0f / 90.0f, 37.0f / 90.0f },
    { "melee.free_chris_mix_leg_3", "Coup de Chris : ennemi étourdi aux jambes (genou de Krauser)", kRe4LeonBank, 0x1B, 300, Reaction::BlowOff,
      0.29f, 0.37f, false, true, 0.61f, 0.69f },
    { "melee.free_chris_mix_leg_4", "Coup de Chris : ennemi étourdi aux jambes (Arm Back)", kChrisListBank, 0x11, 300, Reaction::BlowOff,
      25.0f / 81.0f, 34.0f / 81.0f },
    { "melee.free_chris_mix_leg_5", "Coup de Chris : ennemi étourdi aux jambes (Help)", kChrisListBank, 0x0C, 300, Reaction::BlowOff,
      28.0f / 131.0f, 37.0f / 131.0f, false, true, 1.0f, 0.0f, 80.0f / 131.0f },
    // Ada's RE4 remake blows (user, 2026-12-01, from "Test : coups d'Ada (RE4 Remake)": "3 for the head, 5 for the head, 6 for the head too;
    // 2, 4, 7, 8 and 9 for the legs; 10 is Ada's Leg Back, neither: add it to the free melee"; 1, an elbow for crates, left out):
    // re9_leon_moves.lmt 66-80 (cha8_general 0800, 0900-0908...; the test's n = index 65 + n). Windows: the kicking foot's target over
    // half its rise (scratchpad kick_windows.py, measured on Leon's validated ones too: within 0-4 frames); begins as Leon's: 85 cm of root
    // travel before the blow, the spinning ones (their spine turns 260-660 degrees, or the same ids as Leon's that needed it: 0901-0903,
    // 0906) 16 frames earlier, their last step kept.
    { "melee.free_ada_r_kick_head", "Coup d'Ada (RE4 Remake) : ennemi étourdi à la tête", kRe9Bank, 68, 300, Reaction::BlowOff,
      55.0f / 146.0f, 69.0f / 146.0f, false, true, 1.0f, 0.0f, 1.0f, 21.0f },
    { "melee.free_ada_r_kick_head_2", "Coup d'Ada (RE4 Remake) : ennemi étourdi à la tête (2)", kRe9Bank, 70, 300, Reaction::BlowOff,
      50.0f / 136.0f, 71.0f / 136.0f, false, true, 1.0f, 0.0f, 1.0f, 23.0f },
    { "melee.free_ada_r_kick_head_3", "Coup d'Ada (RE4 Remake) : ennemi étourdi à la tête (3)", kRe9Bank, 71, 300, Reaction::BlowOff,
      54.0f / 138.0f, 70.0f / 138.0f, false, true, 1.0f, 0.0f, 1.0f, 20.0f },
    { "melee.free_ada_r_kick_leg", "Coup d'Ada (RE4 Remake) : ennemi étourdi aux jambes", kRe9Bank, 67, 300, Reaction::KnockDown,
      51.0f / 138.0f, 82.0f / 138.0f, false, true, 1.0f, 0.0f, 1.0f, 42.0f },
    { "melee.free_ada_r_kick_leg_2", "Coup d'Ada (RE4 Remake) : ennemi étourdi aux jambes (2)", kRe9Bank, 69, 300, Reaction::KnockDown,
      59.0f / 138.0f, 67.0f / 138.0f, false, true, 1.0f, 0.0f, 1.0f, 25.0f },
    { "melee.free_ada_r_kick_leg_3", "Coup d'Ada (RE4 Remake) : ennemi étourdi aux jambes (3)", kRe9Bank, 72, 300, Reaction::KnockDown,
      52.0f / 138.0f, 70.0f / 138.0f, false, true, 1.0f, 0.0f, 1.0f, 22.0f },
    { "melee.free_ada_r_kick_leg_4", "Coup d'Ada (RE4 Remake) : ennemi étourdi aux jambes (4)", kRe9Bank, 73, 300, Reaction::KnockDown,
      59.0f / 138.0f, 67.0f / 138.0f, false, true, 1.0f, 0.0f, 1.0f, 25.0f },
    { "melee.free_ada_r_kick_leg_5", "Coup d'Ada (RE4 Remake) : ennemi étourdi aux jambes (5)", kRe9Bank, 74, 300, Reaction::KnockDown,
      48.0f / 136.0f, 87.0f / 136.0f, false, true, 1.0f, 0.0f, 1.0f, 39.0f },
    // Her Leg Back (0908 fatal_VerE, a leap: its spine turns 660 degrees; the test's 10).
    { "melee.free_ada_r_leg_back", "Leg Back d'Ada (RE4 Remake)", kRe9Bank, 75, 300, Reaction::KnockDown,
      50.0f / 201.0f, 80.0f / 201.0f, false, true, 1.0f, 0.0f, 1.0f, 23.0f },
    // The RE5 combos (user, 2026-12-01: "a Chris's combo (RE5), the same model as Chris's RE6 one but with the blows he does on Wesker
    // in the combo, and a Sheva's combo the same"; "the combo has five blows"): the four blows of cEm80ActSyutoRevGo_PL on a stunned
    // Wesker (em80_pl base + 6 / 5 / 8 / 7 for its steps 0-3; Chris's base 0x00, Sheva's 0x64) and the end SyutoRevEnd_PL plays
    // (+ 9), each in place. As the RE6 combos: the first ones light (a flinch, no prompt), the last strong (the chosen prompt). Chris's
    // first is "melee.free_chris_wesker_combo_1" (above). Windows: the striking limb's fastest frames (FK on pl0000, scratchpad
    // wesker_combo_blows.py): Chris's left jab 15-23 of 91, right hook 13-24 of 91, left 20-33 of 93, right body blow 16-28 of 93 (his
    // fists 60-80 cm ahead); Sheva's right kick 14-23 of 91, right high kick 13-26 of 91, left kick 19-29 of 94, right kick 18-36 of 94
    // (her feet 80-100 cm ahead).
    { "melee.free_chris_re5_combo2", "Chris : 2e coup de son combo contre Wesker (RE5)", kWeskerPlayerBank, 0x05, 150, Reaction::Re6Light,
      0.14f, 0.26f, false, false },
    { "melee.free_chris_re5_combo3", "Chris : 3e coup de son combo contre Wesker (RE5)", kWeskerPlayerBank, 0x08, 150, Reaction::Re6Light,
      0.21f, 0.36f, false, false },
    { "melee.free_chris_re5_combo4", "Chris : 4e coup de son combo contre Wesker (RE5)", kWeskerPlayerBank, 0x07, 150, Reaction::Re6Light,
      0.17f, 0.30f, false, false },
    // The end (0x09, 241 frames: a body uppercut at 36, the chin uppercut at 77, a left hook at 119), a pair (user, 2026-12-01: "the 5th
    // blow plays Wesker's synchronised fall: the Majini fall on their belly at the combo's end and die or get up by the damage taken"):
    // the Majini plays Wesker's fall 0xD6 (re4_pairs_shared_origin.lmt 190, tools/re5_wesker_combo_pairs.py: hit at 42 / 82 / 123, thrown
    // onto his belly at 156-200; 0xE7 first, Sheva's: "not in sync"), its damage at the hook.
    { "melee.free_chris_re5_combo5", "Chris : 5e coup de son combo contre Wesker (RE5)", kWeskerPlayerBank, 0x09, 400,
      Reaction::KnockDown, 112.0f / 241.0f, 126.0f / 241.0f, false, true, 1.0f, 0.0f, 1.0f, 0.0f, 190 },
    { "melee.free_sheva_re5_combo1", "Sheva : 1er coup de son combo contre Wesker (RE5)", kWeskerPlayerBank, 0x6A, 150, Reaction::Re6Light,
      0.15f, 0.26f, false, false },
    { "melee.free_sheva_re5_combo2", "Sheva : 2e coup de son combo contre Wesker (RE5)", kWeskerPlayerBank, 0x69, 150, Reaction::Re6Light,
      0.14f, 0.29f, false, false },
    { "melee.free_sheva_re5_combo3", "Sheva : 3e coup de son combo contre Wesker (RE5)", kWeskerPlayerBank, 0x6C, 150, Reaction::Re6Light,
      0.20f, 0.31f, false, false },
    { "melee.free_sheva_re5_combo4", "Sheva : 4e coup de son combo contre Wesker (RE5)", kWeskerPlayerBank, 0x6B, 150, Reaction::Re6Light,
      0.19f, 0.38f, false, false },
    // The end (0x6D, 268 frames: her flip kick at 39-42, then a kick forward at 132-149, her root 70-100 cm ahead), a pair as Chris's:
    // the Majini plays Wesker's fall 0xE7 (slot 192: head up at 43, turned at 142-146, on his face at 249-300), its damage at the kick.
    { "melee.free_sheva_re5_combo5", "Sheva : 5e coup de son combo contre Wesker (RE5)", kWeskerPlayerBank, 0x6D, 400,
      Reaction::KnockDown, 134.0f / 268.0f, 152.0f / 268.0f, false, true, 1.0f, 0.0f, 1.0f, 0.0f, 192 },
    // RE6's Ground is one for every character but Jake (AcA 2C): Leon's row twice (user, 2026-12-01: "duplicate Leon's Ground as a Chris
    // RE6 Ground, so I can set two kinds of damage with the same animation"), its own table line.
    { "melee.free_re6_chris_ground", "Ground de Chris (RE6)", kRe6MeleeBank, 12, 400, Reaction::Ground, 0.30f, 0.40f },
    // Each kick group's first animation (its row's own) as a row of its own (user, 2026-12-01: "include Leon Remake's, Leon RE9's and Ada
    // Remake's moves in the free melee: I can choose them one by one or the random one with the blow head / blow leg row, whose stats
    // every drawn blow then takes; one chosen alone takes its own"): drawn by the row in its place (RandomKickVariant), listed after it.
    { "melee.free_re9_kick_head_1", "Coup de Leon (RE9) : ennemi étourdi à la tête (1)", kRe9Bank, 2, 300, Reaction::BlowOff,
      20.0f / 139.0f, 38.0f / 139.0f, false, true, 1.0f, 0.0f, 99.0f / 139.0f },
    { "melee.free_re9_kick_leg_1", "Coup de Leon (RE9) : ennemi étourdi aux jambes (1)", kRe9Bank, 6, 300, Reaction::KnockDown,
      21.0f / 127.0f, 47.0f / 127.0f, false, true, 1.0f, 0.0f, 63.0f / 127.0f },
    { "melee.free_leon_r_kick_head_1", "Coup de Leon (RE4 Remake) : ennemi étourdi à la tête (1)", kRe9Bank, 17, 300, Reaction::BlowOff,
      56.0f / 138.0f, 70.0f / 138.0f, false, true, 1.0f, 0.0f, 1.0f, 42.0f },
    { "melee.free_leon_r_kick_leg_1", "Coup de Leon (RE4 Remake) : ennemi étourdi aux jambes (1)", kRe9Bank, 19, 300, Reaction::KnockDown,
      50.0f / 136.0f, 80.0f / 136.0f, false, true, 1.0f, 0.0f, 1.0f, 26.0f },
    { "melee.free_ada_r_kick_head_1", "Coup d'Ada (RE4 Remake) : ennemi étourdi à la tête (1)", kRe9Bank, 68, 300, Reaction::BlowOff,
      55.0f / 146.0f, 69.0f / 146.0f, false, true, 1.0f, 0.0f, 1.0f, 21.0f },
    { "melee.free_ada_r_kick_leg_1", "Coup d'Ada (RE4 Remake) : ennemi étourdi aux jambes (1)", kRe9Bank, 67, 300, Reaction::KnockDown,
      51.0f / 138.0f, 82.0f / 138.0f, false, true, 1.0f, 0.0f, 1.0f, 42.0f },
};
// The stamps' zombies brought 0-28 cm nearer Chris where his foot fell short of the head, the one from behind 40 cm across (its head was off to his left) (tools/re9_wall_fit.py; user, 2026-11-17: "bring
// Chris himself nearer instead" of stretching his leg).
// Their placement (research/re9/wall_pairs.json from wall_planes.py: the zombie meets the wall square - kicked or stamped from the front its
// back against it, from behind its front - at its body's farthest point that way over the whole move; x Leon's scale, RE5 cm): the wall's
// way from player 1's facing (degrees, + towards his left), its distance from his place along that way, the Majini's start (its root) to
// his left and ahead, its facing from his (degrees, + to the left); the zombie between 31 and 88 cm from the wall.
struct Re9WallPair {
    const char* id;
    float wallDeg, wallCm, left, ahead, yawDeg;
    int middleBlow;  // the stamps' middle blow (Leon's frame): its sound alone; -1 none
};
constexpr Re9WallPair kRe9WallPairs[] = {
    { "melee.free_re9_wall_stomp_front", 0.0f, 191.7f, -4.1f, 132.8f, -180.0f, 109 },
    { "melee.free_re9_wall_stomp_front_left", 45.0f, 149.1f, -5.8f, 145.1f, -135.0f, 101 },
    { "melee.free_re9_wall_stomp_front_right", -45.0f, 140.7f, 4.3f, 149.5f, 135.0f, 112 },
    { "melee.free_re9_wall_stomp_back", 0.0f, 191.1f, -39.9f, 129.4f, 0.0f, 113 },
    { "melee.free_re9_wall_stomp_back_left", 45.0f, 182.6f, 24.9f, 149.4f, 45.0f, 108 },
    { "melee.free_re9_wall_stomp_back_right", -45.0f, 173.0f, -11.3f, 141.6f, -45.0f, 109 },
    { "melee.free_re9_wall_kick_front", 0.0f, 264.4f, -38.5f, 171.9f, -180.0f, -1 },
    { "melee.free_re9_wall_kick_front_left", 45.0f, 206.1f, 0.9f, 164.2f, -135.0f, -1 },
    { "melee.free_re9_wall_kick_front_right", -45.0f, 200.4f, 10.7f, 189.2f, 135.0f, -1 },
    { "melee.free_re9_wall_kick_back", 0.0f, 271.9f, -8.8f, 203.8f, 0.0f, -1 },
    { "melee.free_re9_wall_kick_back_left", 45.0f, 191.0f, 28.0f, 116.4f, 45.0f, -1 },
    { "melee.free_re9_wall_kick_back_right", -45.0f, 175.1f, 5.8f, 175.1f, -45.0f, -1 },
};
const Re9WallPair* Re9WallOf(const char* id) {
    for (const Re9WallPair& r : kRe9WallPairs)
        if (std::strcmp(r.id, id) == 0) return &r;
    return nullptr;
}
int Re9WallMiddleBlow(const char* id) {
    const Re9WallPair* r = Re9WallOf(id);
    return r ? r->middleBlow : -1;
}
// The kicks' zombie sides: "_down" at the slot, "_die" at the next (tools/re9_wall_pairs.py).
bool Re9WallKick(const char* id) { return std::strncmp(id, "melee.free_re9_wall_kick", 24) == 0; }
// The stamps' zombie ends sitting against the wall (research/re9/wall_ends.py: hips on the floor, head 56-72 cm up): its own death at the end
// slumps it away from the wall, face down from the front (27-29: its back to the wall), face up from behind (30-32: facing it).
// The corpses kept on their pair's last pose in the story (their own lying death would snap them: the pair's unit is far from the body):
// RE9's wall stamps (sitting against the wall) and RE9's gun finishers' victims (user, 2026-11-17: "sometimes, after the head blows up,
// the victim moves to the left, with every finisher, not often" - its own death on its back realigned under it, 1 s after the shot).
bool Re9WallSitting(int victim) { return (victim >= 27 && victim <= 32) || (victim >= 51 && victim <= 53); }
bool SettlePinned(uintptr_t e, const char* why);  // below
// "Exécution contre un mur (RE9)", the free melee table's one row for all of them (user, 2026-11-17: "the power of each RE9 move is useless:
// whatever it is, the head blown plays if the enemy dies and the other if it survives; one option grouping RE9's animations, its damage
// deciding: killing, the ones that kill, else the pins"): its damage (kRe9WallDamage x the row's multiplier) or its one-hit kill. At or
// under it the enemy's health gets a stamp (killed, its head blown), else a kick pinning it (that damage, alive).
constexpr const char* kRe9WallRow = "melee.free_re9_wall";
constexpr int kRe9WallDamage = 300;
// RE6's executions against a wall, a table or a barrier (not the heights' nor the kick into the void): that option's.
bool EnvCriticalMove(const char* id) {
    return std::strncmp(id, "melee.free_re6_common_env_wall", 30) == 0 || std::strncmp(id, "melee.free_re6_common_env_table_", 32) == 0 ||
           std::strncmp(id, "melee.free_re6_common_env_barrier_", 34) == 0;
}
int Re9WallDamage(bool& kill) {
    MoveTuning tuning;
    const bool tuned = GetMoveTuning(kRe9WallRow, tuning) && !tuning.HitsDefault();
    kill = (tuned && tuning.kill) || EnvCriticalForced();  // forced critical: always the killing stamps (their head blown)
    return tuned ? static_cast<int>(static_cast<float>(kRe9WallDamage) * tuning.damage + 0.5f) : kRe9WallDamage;
}
// The Majini a kick pinned and left alive (TickThrown, at the end of its "_down" side): staggered with the game's prompt (Re9PinnedNow).
std::atomic<uintptr_t> g_re9Pinned{ 0 };
constexpr float kRe9FinisherReach = 160.0f;  // cm from its hips: its Finisher prompt shown (TickDropPrompt)
// RE9's axe counters' Majini held on their knees (user, 2026-11-19: "change the mechanism: in RE9 you can chain enemies on their knees"):
// each on its own kneeling loop under its body (tools/re9_axe_held_loops.py: re4_pairs_shared_origin 150-152 for the sides 136 / 138 / 140,
// the body turned kAxeHeldYaw from the pair's unit), out of the pair - several at once -, kAxeHeldMs each (user: "0.75 is enough": 75 % of
// RE9's pin), the Finisher prompt on the nearest (TickDropPrompt), then its kneeling state 14.
constexpr int kAxeHeldLoopSlot = 200;  // tools/re9_axe_held_loops.py LOOP_FIRST
constexpr float kAxeHeldYaw[3] = { 169.5f, 166.5f, -173.4f };
constexpr DWORD kAxeHeldMs = 3750;
// Then rising from its knees (RiseFromKnees: the leg shot's kneel 0x520 from its rise), its Finisher prompt kept until it stands (user,
// 2026-11-19: "keep the finisher during the rise too, only after an axe counter" - the game's own prompt there is gone before its end).
constexpr uint32_t kKneelRiseMotion = 0x520;
constexpr float kKneelRiseFrame = 62.0f;
constexpr float kKneelRiseBlend = 10.0f;
struct AxeHeld {
    std::atomic<uintptr_t> unit{ 0 };
    std::atomic<uint32_t> loop{ 0 };
    std::atomic<DWORD> tick{ 0 };
    std::atomic<bool> rising{ false };
};
AxeHeld g_axeHeld[6];
// Any of them (held or rising): the Finisher prompt's.
int AxeFinisherIndex(uintptr_t e) {
    for (int i = 0; e && i < static_cast<int>(std::size(g_axeHeld)); ++i)
        if (g_axeHeld[i].unit.load() == e) return i;
    return -1;
}
// Held on its knees (its loop, its requests refused).
int AxeHeldIndex(uintptr_t e) {
    const int i = AxeFinisherIndex(e);
    return i >= 0 && !g_axeHeld[i].rising.load() ? i : -1;
}
void DropAxeHeld(uintptr_t e) {
    if (const int i = AxeFinisherIndex(e); i >= 0) {
        g_axeHeld[i].unit = 0;
        g_axeHeld[i].rising = false;
    }
}
// action_log.cpp's enemy request hook: a held one keeps its kneeling hold - every request refused but a hit's or its death's (user,
// 2026-11-19: "they fall flat on their belly when let go": its carrier action ended into RiseFaceDown 0x6B after 1-2 s).
bool AxeHeldRefusesImpl(uintptr_t e, int action) {
    if (AxeHeldIndex(e) < 0 || action == 0x9C) return false;
    // a Majini's hits and deaths (cEm10ActDmg* / Dead*: 0x6C-0x8F) let through; its rises (0x6A / 0x6B), waits, moves, attacks refused
    if (action >= 0x6C && action <= 0x8F) return false;
    static int logged = 0;
    if (logged < 20) {
        ++logged;
        LOG("wesker moves: %08X held by RE9's axe counter: its request %X refused", static_cast<unsigned>(e), action);
    }
    return true;
}

std::atomic<DWORD> g_re9PinnedTick{ 0 };
// RE9's pinned pose held (user, 2026-11-17: "play RE9's waiting execution and open a finisher, not a head flash"): its "_down" side looped
// on its still part this long after player 1 is free, the game's Finisher prompt on it (TickDropPrompt kind 2: Front facing it, Back from
// behind). Pressed (user: "the finisher must not be a wall execution: refuse every execution against the scenery on an enemy in finisher
// position, RE6's too; only the other prompts"): the game's Finisher request goes through (swaps.cpp, Re9FinisherPress), the Majini let go
// under its body and staggered by TickThrown for its blow, no execution against the scenery on it meanwhile (Re9PinnedNow).
constexpr DWORD kRe9PinnedHold = 5000;
// RE9's axe counter's: 75 % of it (user, 2026-11-19: "they stay exposed far too long, 0.75 is enough").
std::atomic<bool> g_re9PinnedAxe{ false };
DWORD Re9PinnedHoldMs() { return g_re9PinnedAxe.load() ? kRe9PinnedHold * 3 / 4 : kRe9PinnedHold; }
std::atomic<bool> g_re9PinnedBack{ false };
std::atomic<uintptr_t> g_re9FinisherAsked{ 0 };    // the prompt pressed (game thread): held pinned until the blow lands (SettlePinned)
std::atomic<DWORD> g_re9PressTick{ 0 };
// The pinned pose as a loop under its own body (user, 2026-11-17: "his finisher always goes the wrong way, as if the enemy were not where it
// really is" - the pair's unit stayed at player 1's place, its body 1.2-2 m off it, and the game aims at the unit): re4_pairs_shared_origin.lmt
// 45-50 (tools/re9_wall_pinned.py: each kick's "_down" side re-expressed under its hips, turned by its body's facing kRe9PinnedYaw from the
// pair's, looped); its unit put under its hips, turned so, the loop on its layer 0 (the unit's SetMotion, VA 0x84CFF0).
constexpr int kRe9PinnedLoopSlot = 45;
// The wall of RE9's pair under way (its plane, n towards the room) and its victim: let go with its collision back, the unit put kRe9WallClear
// cm off it at least (user, 2026-11-17: "the enemies go through the walls" - its capsule, under its hips 10-30 cm from the wall, began
// inside it and the game pushed it out on either side).
constexpr float kRe9WallClear = 35.0f;
std::atomic<uintptr_t> g_re9WallUnit{ 0 };
float g_re9WallPlane[3]{};  // n.x, n.z, d (written with g_re9WallUnit on the render thread, read when it is let go)
void ClearOfRe9Wall(uintptr_t e, float (&place)[3]) {
    if (!e || e != g_re9WallUnit.load()) return;
    const float dist = g_re9WallPlane[0] * place[0] + g_re9WallPlane[1] * place[2] + g_re9WallPlane[2];
    if (dist >= kRe9WallClear) return;
    place[0] += g_re9WallPlane[0] * (kRe9WallClear - dist);
    place[2] += g_re9WallPlane[1] * (kRe9WallClear - dist);
    LOG("wesker moves: %08X let go %.0f cm off the wall (its hips %.0f cm from it)", static_cast<unsigned>(e), kRe9WallClear, dist);
}
constexpr float kRe9PinnedYaw[6] = { -173.2f, -128.1f, 141.8f, -12.6f, 32.4f, -58.5f };
std::atomic<uint32_t> g_re9PinnedLoop{ 0 };  // its motion id in the Majini's lists
bool UnitSetMotion(uintptr_t unit, uint32_t layer, uint32_t motion, float blend, uint32_t mode, float start) {
    using SetMotionFn = uint32_t(__fastcall*)(void* self, void* edx, uint32_t layer, uint32_t motion, float blend, float start, float speed,
                                              uint32_t mode);
    __try {
        reinterpret_cast<SetMotionFn>(mem::Rva(0x44CFF0))(reinterpret_cast<void*>(unit), nullptr, layer, motion, blend, start, 1.0f, mode);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
std::atomic<uintptr_t> g_pairLockDrop{ 0 };         // TickPairLock lets this unit go at once (SettlePinned from the game thread)
// Mercenaries (as dying.cpp: the merc object's mode, RVA 0x315B20's test): there a corpse left in a pair's motion never despawned.
bool MercenariesNow() {
    uint32_t mode = 0;
    const uintptr_t at = mem::Chain(reinterpret_cast<uintptr_t>(mem::Rva(0xE340A4)), { 0, 0x1042C, 0x58 });
    return at && mem::Read(at, mode) && (mode == 1 || mode == 2 || mode == 5);
}
constexpr int kThrowMove = 5, kThrow2Move = 12, kThrow2Catch = 20;
constexpr bool SameId(const char* a, const char* b) {
    while (*a && *a == *b) {
        ++a;
        ++b;
    }
    return *a == *b;
}
constexpr int CombatIndex(const char* id) {
    for (int k = 0; k < static_cast<int>(std::size(kCombat)); ++k)
        if (SameId(kCombat[k].id, id)) return k;
    return -1;
}
// By its id (2026-11-09: it was the table's last line, and since the RE6 dodges were added after it on 2026-11-08 "Projection de Josh"
// played RE6's rise from the dodge in place).
constexpr int kJoshCounterMove = CombatIndex("melee.free_josh_counter");
constexpr int kRe6CounterMove = CombatIndex("melee.free_re6_counter_leap");
constexpr int kRe6CounterLongMove = CombatIndex("melee.free_re6_counter_leap_long");
// swaps.cpp's melee swap entries name these by their index (kSwapEntries' third field).
static_assert(kRe6CounterMove >= 0 && kRe6CounterLongMove >= 0 && CombatIndex("melee.free_re6_leon_arm_front") == 85 &&
              CombatIndex("melee.free_re6_jake_arm_front") == 86 && CombatIndex("melee.free_re6_ada_arm_front") == 87 &&
              CombatIndex("melee.free_re6_helena_arm_front") == 88 && CombatIndex("melee.free_re6_leon_ground") == 89 &&
              CombatIndex("melee.free_re6_ground_attack_long") == 90 && CombatIndex("melee.free_re6_ground_attack_knife") == 91);
constexpr int kRe6GroundLongMove = 90, kRe6GroundKnifeMove = 91;
// The RE6 melee's moves: the combos by the per-character choice (0 none, 1 Chris, 2 Leon, 3 Helena, 4 Jake, 5 Sherry, 6 Chris RE5,
// 7 Sheva RE5), up to four blows each (the RE5 ones: their four on Wesker; -1 after the last).
constexpr int kRe6ComboCount = 8, kRe6ComboBlows = 5;
constexpr int kRe6Combo[kRe6ComboCount][kRe6ComboBlows] = {
    { -1, -1, -1, -1, -1 },
    { CombatIndex("melee.free_re6_chris_combo1"), CombatIndex("melee.free_re6_chris_combo2"), -1, -1, -1 },
    { CombatIndex("melee.free_re6_leon_combo1"), CombatIndex("melee.free_re6_leon_combo2"), -1, -1, -1 },
    { CombatIndex("melee.free_re6_helena_combo1"), CombatIndex("melee.free_re6_helena_combo2"), -1, -1, -1 },
    { CombatIndex("melee.free_re6_jake_combo1"), CombatIndex("melee.free_re6_jake_combo2"), -1, -1, -1 },
    { CombatIndex("melee.free_re6_common_x41_1"), CombatIndex("melee.free_re6_common_x41_2"), -1, -1, -1 },
    { CombatIndex("melee.free_chris_wesker_combo_1"), CombatIndex("melee.free_chris_re5_combo2"), CombatIndex("melee.free_chris_re5_combo3"),
      CombatIndex("melee.free_chris_re5_combo4"), CombatIndex("melee.free_chris_re5_combo5") },
    { CombatIndex("melee.free_sheva_re5_combo1"), CombatIndex("melee.free_sheva_re5_combo2"), CombatIndex("melee.free_sheva_re5_combo3"),
      CombatIndex("melee.free_sheva_re5_combo4"), CombatIndex("melee.free_sheva_re5_combo5") } };
static_assert(kRe6Combo[6][0] >= 0 && kRe6Combo[6][4] >= 0 && kRe6Combo[7][4] >= 0);
// The RE5 combos' rows' help (N_: collected for the translations).
constexpr const char* kRe5ComboHelp = N_(
    "Un coup du combo de ce personnage sur Wesker étourdi (Resident Evil 5), joué sur place dès qu'on appuie sur le "
    "raccourci. Avec « Combo de Chris (RE5) » ou « Combo de Sheva (RE5) » dans « Corps à corps RE6 de ... », la "
    "touche d'attaque enchaîne les cinq : appuyer à nouveau pendant un coup pour le suivant. Les quatre premiers "
    "font sursauter l'ennemi ; au dernier, un Majini tombe sur le ventre comme Wesker à la fin du combo (synchronisé) : "
    "il meurt si les dégâts l'achèvent, sinon il se relève. Les coups sont faits sur place : être près de l'ennemi.");
constexpr bool Re6ComboBlow(int k) {
    for (int c = 1; c < kRe6ComboCount; ++c)
        for (int b = 0; b < kRe6ComboBlows; ++b)
            if (k >= 0 && k == kRe6Combo[c][b]) return true;
    return false;
}
constexpr int kRe6Long1 = CombatIndex("melee.free_re6_common_long1"), kRe6Long2 = CombatIndex("melee.free_re6_common_long2");
constexpr int kRe6Sprints[4] = { CombatIndex("melee.free_re6_common_shoulder"), CombatIndex("melee.free_re6_common_jump_kick"),
                                 CombatIndex("melee.free_re6_common_sprint_var"), CombatIndex("melee.free_re9_dash_kick") };
static_assert(kRe6Sprints[3] >= 0);
constexpr int kRe6Elbows[2] = { CombatIndex("melee.free_re6_common_elbow"), CombatIndex("melee.free_re6_common_elbow_var") };
constexpr int kRe6Tired = CombatIndex("melee.free_re6_common_tired");
constexpr int kRe6CrateHigh = CombatIndex("melee.free_re6_common_crate_high"), kRe6CrateLow = CombatIndex("melee.free_re6_common_crate_low");
static_assert(kRe6Combo[5][1] >= 0 && kRe6Long2 >= 0 && kRe6Sprints[2] >= 0 && kRe6Elbows[1] >= 0 && kRe6Tired >= 0 && kRe6CrateLow >= 0);
// The RE6 melee's own blows leave player 1 vulnerable (user, 2026-11-09: "the RE6 free attack must not make me invincible, I could
// avoid every hit by spamming it"): the combos, the two-handed weapon's, the sprint attacks, the elbows, the tired and crate blows.
constexpr int kKnifeRepairMove = CombatIndex("melee.free_knife_repair_anim");
static_assert(kKnifeRepairMove >= 0);
constexpr bool Re6MeleeVulnerable(int k) {
    if (k == kKnifeRepairMove) return true;  // a reload: no invincibility
    if (Re6ComboBlow(k)) return true;
    return k == kRe6Long1 || k == kRe6Long2 || k == kRe6Sprints[0] || k == kRe6Sprints[1] || k == kRe6Sprints[2] || k == kRe6Sprints[3] ||
           k == kRe6Elbows[0] || k == kRe6Elbows[1] || k == kRe6Tired || k == kRe6CrateHigh || k == kRe6CrateLow;
}
// "Ciblage automatique de la série (RE6)" (user, 2026-11-12: "only the two blows of the series, still not the sprint attacks nor the
// back elbows"; on by default): the two blows of each combo and of the two-handed weapon turned to the nearest enemy (3 m) at their start.
std::atomic<bool> g_re6SeriesAim{ true };
constexpr bool Re6SeriesMove(int k) {
    return Re6ComboBlow(k) || k == kRe6Long1 || k == kRe6Long2;
}
// The RE6 pairs: swaps.cpp names them by index (130-144); Jake's Ground face down is his Ground's variant (no row of its own).
static_assert(CombatIndex("melee.free_re6_leon_leg_back") == 130 && CombatIndex("melee.free_re6_ada_leg_back") == 144);
constexpr int kRe6JakeGround = CombatIndex("melee.free_re6_jake_ground"), kRe6JakeGroundBelly = CombatIndex("melee.free_re6_jake_ground_belly");
// The RE6 parry's counters (PlayRe6Counter's order: Piers, Chris, Jake, Leon, Ada, the bayonet).
constexpr int kRe6Counters[6] = { CombatIndex("melee.free_re6_counter_piers"), CombatIndex("melee.free_re6_counter_chris"),
                                  CombatIndex("melee.free_re6_counter_jake"), CombatIndex("melee.free_re6_counter_leon"),
                                  CombatIndex("melee.free_re6_counter_ada"), CombatIndex("melee.free_re6_counter_bayonet") };
static_assert(kRe6Counters[0] >= 0 && kRe6Counters[5] >= 0);
constexpr int kRe6Sweep = CombatIndex("melee.free_re6_counter_sweep");
constexpr int kLedgeKickMove = CombatIndex("melee.free_re6_common_ledge_kick");  // the kick into the void (LedgeKickFall)
static_assert(kRe6Sweep >= 0);
constexpr bool Re6CounterMove(int k) {
    for (int c : kRe6Counters)
        if (k == c) return true;
    return false;
}
// swaps.cpp names these by index (kSwapEntries, 112-129).
static_assert(CombatIndex("melee.free_re6_chris_arm_front") == 112 && CombatIndex("melee.free_re6_jake_clear_kick") == 129);
constexpr int kRe6CrouchMove = CombatIndex("melee.free_re6_crouch");
constexpr int kRe6SlideTurnMove = CombatIndex("melee.free_re6_slide_turn");
constexpr uint16_t kRe6SlideTurn = 51;  // re6_evade.lmt: one hand, +1 two hands
static_assert(kRe6SlideTurnMove >= 0);
static_assert(CombatIndex("melee.free_re6_chris_leg_back") == 153);  // swaps.cpp's "Leg Back Chris RE6"
static_assert(CombatIndex("melee.free_re6_common_knife_counter") == 154 && CombatIndex("melee.free_re6_common_throat_cut") == 155);
// swaps.cpp's "Leon RE9 / RE4 Remake" kick rows (kActions: 282, 286, 290, 296).
static_assert(CombatIndex("melee.free_re9_kick_head") == 282 && CombatIndex("melee.free_re9_kick_leg") == 286 &&
              CombatIndex("melee.free_leon_r_kick_head") == 290 && CombatIndex("melee.free_leon_r_kick_leg") == 296);
constexpr int kRe9TestMove = CombatIndex("melee.test_re9_anim");
static_assert(kRe9TestMove >= 0);
// A kick group's row (its first line) and its "_<n>" variants (user, 2026-11-27: one line per stagger, its animations at random).
constexpr const char* kKickGroups[] = { "melee.free_re9_kick_head", "melee.free_re9_kick_leg", "melee.free_leon_r_kick_head",
                                        "melee.free_leon_r_kick_leg", "melee.free_chris_mix_head", "melee.free_chris_mix_leg",
                                        "melee.free_ada_r_kick_head", "melee.free_ada_r_kick_leg" };
// swaps.cpp's "Ada RE4 Remake Coup" rows (kActions: 313, 316).
static_assert(CombatIndex("melee.free_ada_r_kick_head") == 313 && CombatIndex("melee.free_ada_r_kick_leg") == 316);
// swaps.cpp's "Chris RE5 Coup" mix rows (kActions: 303, 308).
static_assert(CombatIndex("melee.free_chris_mix_head") == 303 && CombatIndex("melee.free_chris_mix_leg") == 308);
bool KickGroupVariant(const char* id) {
    for (const char* row : kKickGroups) {
        const size_t n = std::strlen(row);
        if (std::strncmp(id, row, n) == 0 && id[n] == '_') return true;
    }
    return false;
}
// Every line of a group hits as its row (user, 2026-11-27: "the animations inside the randomisation all have the same damage, effect,
// critical...: I set them in the row and an animation drawn does not take its own move's values" - an Arm Front drawn on the head pushed the
// enemy back instead of throwing it): the same base damage and default reaction as the row (the table's multipliers and choices are the row's
// through melee_tuning.cpp SharedTuningId).
constexpr bool StartsWith(const char* s, const char* prefix) {
    while (*prefix)
        if (*s++ != *prefix++) return false;
    return true;
}
constexpr bool KickGroupsUniform() {
    for (const char* row : kKickGroups) {
        const int r = CombatIndex(row);
        if (r < 0) return false;
        size_t n = 0;
        while (row[n]) ++n;
        for (const CombatMove& m : kCombat)
            if (StartsWith(m.id, row) && m.id[n] == '_' && (m.damage != kCombat[r].damage || m.reaction != kCombat[r].reaction)) return false;
    }
    return true;
}
static_assert(KickGroupsUniform(), "a random group's line differs from its row (damage / reaction)");
// The move a kick group's row plays: one of its lines at random, not the one it played last (StartCombatMove); any other move: itself.
int RandomKickVariant(int k) {
    if (k < 0 || k >= static_cast<int>(std::size(kCombat))) return k;
    int group = -1;
    for (int g = 0; g < static_cast<int>(std::size(kKickGroups)); ++g)
        if (std::strcmp(kCombat[k].id, kKickGroups[g]) == 0) group = g;
    if (group < 0) return k;
    const char* row = kKickGroups[group];
    const size_t n = std::strlen(row);
    int members[16]{};
    int count = 0;
    bool hasFirst = false;  // its "_1" line: the row's own motion (2026-12-01), the row itself not drawn then
    for (int j = 0; j < static_cast<int>(std::size(kCombat)); ++j)
        hasFirst = hasFirst || (std::strncmp(kCombat[j].id, row, n) == 0 && std::strcmp(kCombat[j].id + n, "_1") == 0);
    for (int j = 0; j < static_cast<int>(std::size(kCombat)) && count < 16; ++j)
        if ((j == k && !hasFirst) || (std::strncmp(kCombat[j].id, row, n) == 0 && kCombat[j].id[n] == '_')) members[count++] = j;
    static int last[std::size(kKickGroups)] = { -1, -1, -1, -1, -1, -1, -1, -1 };
    static uint32_t seed = 0;
    if (!seed) seed = GetTickCount() | 1u;
    int pick = k;
    for (int tries = 0; tries < 8; ++tries) {
        seed ^= seed << 13;
        seed ^= seed >> 17;
        seed ^= seed << 5;
        pick = members[seed % static_cast<uint32_t>(count)];
        if (count < 2 || pick != last[group]) break;
    }
    last[group] = pick;
    LOG("wesker moves: %s -> %s (one of %d at random)", kCombat[k].name, kCombat[pick].name, count);
    return pick;
}
static_assert(kJoshCounterMove >= 0 && kRe6CrouchMove >= 0);
bool ThrowMove(int k) { return k == kThrowMove || k == kThrow2Catch; }
constexpr float kReach = 220.0f, kHeight = 150.0f, kArc = 1.3f;  // cm, cm, radians either side
constexpr uintptr_t kJillVtable = 0xB8EA40, kWeskerVtable = 0xB8BE60;  // uEm83, uEm80 (RVA)
constexpr uintptr_t kFinalWeskerVtable = 0xB8C300;                      // uEm81, the final fight (RVA)
constexpr uintptr_t kLinWeskerVtable = 0xB8C0B0;                        // uEmA2, Lost in Nightmares (RVA)
constexpr uintptr_t kReaperVtable = 0xB7AA88;                          // uEm34 (RVA)
constexpr uintptr_t kExecutionerClass = 0xB748A8, kChainsawClass = 0xB75B20;  // uEm20, uEm22 (RVA)
constexpr uintptr_t kNightmareExecutionerClass = 0xB74E38;  // uEm27, Lost in Nightmares (the Executioner's actions)

struct ActiveMove {
    const CombatMove* move = nullptr;
    uint32_t motion = 0;
    DWORD start = 0;
    bool seen = false;  // its motion has been seen on layer 0
    uintptr_t hit[16] = {};
    int hits = 0;
    bool worn = false;  // its knife's durability worn (RE6's knife moves, once a move)
    uintptr_t only = 0;  // the throw: its Majini alone
    float yaw = 0.0f;    // his facing at the start: the hits' direction (the back kick turns him during the motion)
    int window = 0;      // the hit window in progress (1 / 2)
    bool cut = false;    // its end asked (CombatMove::end)
    bool cue = false;    // its sound-only blow played (SoundOnlyBlowFrame)
    bool kicked = false; // the dog escape handed to the game's release (TickDogKnifeOut)
    bool stab = false;   // its knife's hit played (KnifeStabFrame)
    bool shot = false;   // its gun's shot played (GunFinisherShotFrame)
    uint8_t sharpen = 0; // the knife repair's sharpening sounds played (PlaySharpenCue: one bit each)
    DWORD paid = 0;      // the stamina payment it made (StaminaLastSpendTick), given back if it ends before it could strike
    float reached = 0.0f;  // the furthest part of its motion played
    // The free melee table line it is tuned by (user, 2026-12-01): a kick group's row for every animation it draws, a line's own when it
    // is started alone.
    const char* tuning = nullptr;
};
ActiveMove g_active;  // render thread
std::atomic<bool> g_invulnerable{ false };

void TickStolenWeapon(uintptr_t p) {
    const float at = g_active.move ? StealFrame(g_active.move->id) : -1.0f;
    // Research (user, 2026-11-11: "the weapon stays in the enemy's hand instead of going into Chris's", "I think it fights between the
    // two hands"; traced: the world matrix made by the hooked VA 0x48ABA0 every frame, then moved by VA 0xB540D0's offset): where the
    // weapon, its first joint, player 1's hand and the Majini's hand are, every 100 ms of the hold.
    if (g_stolenFrom && at >= 0.0f) {
        static ULONGLONG told = 0;
        uintptr_t weapon = 0, wj = 0;
        float wpos[3]{}, jpos[3]{}, mine[3]{}, its[3]{};
        if (GetTickCount64() - told > 100 && mem::Read(g_stolenFrom + 0x1B6C, weapon) && weapon &&
            mem::SafeRead(reinterpret_cast<void*>(weapon + 0xD0), wpos, sizeof(wpos))) {
            told = GetTickCount64();
            if (mem::Read(weapon + 0x318, wj) && wj) mem::SafeRead(reinterpret_cast<void*>(wj + 0x80), jpos, sizeof(jpos));
            JointWorldById(p, 8, mine);
            JointWorldById(g_stolenFrom, 8, its);
            float frame = 0.0f;
            mem::Read(p + 0x398, frame);
            LOG("stolen weapon research: frame %.0f, weapon (%.0f %.0f %.0f), its joint 0 (%.0f %.0f %.0f), player 1's hand (%.0f %.0f %.0f) %.0f cm, "
                "the Majini's (%.0f %.0f %.0f) %.0f cm", frame, wpos[0], wpos[1], wpos[2], jpos[0], jpos[1], jpos[2], mine[0], mine[1], mine[2],
                std::hypot(wpos[0] - mine[0], wpos[1] - mine[1], wpos[2] - mine[2]), its[0], its[1], its[2],
                std::hypot(wpos[0] - its[0], wpos[1] - its[1], wpos[2] - its[2]));
        }
    }
    if (at >= 0.0f && g_stolenFrom) {  // its hand: the left one (the other than the Majini's) until StealRightFrame
        float frame = 0.0f;
        uint32_t motion = 0;
        if (mem::Read(p + 0x384, motion) && (motion & 0xFFFF) == (g_active.motion & 0xFFFF) && mem::Read(p + 0x398, frame)) {
            const uint32_t hand = frame < StealRightFrame(g_active.move->id) ? (g_stolenBaseJoint == 8 ? 13u : 8u) : g_stolenBaseJoint;
            if (hand != g_stolenHand) {
                g_stolenHand = hand;
                SetStolenWeaponHand(hand);
                LOG("wesker moves: the stolen weapon in player 1's %s hand at frame %.0f", hand == 8 ? "right" : "left", frame);
            }
        }
    }
    if (at < 0.0f || g_stolenFrom) return;  // taken once, kept to the move's end
    uintptr_t victim = g_pairVictim.load(std::memory_order_relaxed);
    if (!victim) victim = g_pairCorpse.load(std::memory_order_relaxed);  // killed at the blow (the steal's at frame 80)
    uint32_t motion = 0;
    float frame = 0.0f;
    uintptr_t weapon = 0;
    if (!victim || !mem::Read(p + 0x384, motion) || (motion & 0xFFFF) != (g_active.motion & 0xFFFF) || !mem::Read(p + 0x398, frame) ||
        frame < at || !mem::Read(victim + 0x1B6C, weapon) || !weapon)
        return;
    if (g_stolenDrop.weapon) {
        DropStolenWeapon(g_stolenDrop.weapon, g_stolenDrop.majini, g_stolenDrop.feet);
        g_stolenDrop = {};
    }
    g_stolenFrom = victim;
    uint32_t base = 8;
    g_stolenBaseJoint = mem::Read(weapon + 0x1C, base) && base == 13 ? 13 : 8;
    g_stolenHand = frame < StealRightFrame(g_active.move->id) ? (g_stolenBaseJoint == 8 ? 13u : 8u) : g_stolenBaseJoint;
    SetStolenWeaponHand(g_stolenHand);
    SetStolenWeapon(weapon, victim, p);
    const char* cls = UnitClassName(weapon);
    LOG("wesker moves: %s: the weapon of %08X (%s) in player 1's %s hand at frame %.0f", g_active.move->name, static_cast<unsigned>(victim),
        cls ? cls : "?", g_stolenHand == 8 ? "right" : "left", frame);
}
uintptr_t g_caught = 0;  // Jill in the game's throw (render thread)
DWORD g_caughtStart = 0;
bool g_caughtPlayed = false;  // player 1 entered the throw's event action

float YawOf(uintptr_t unit) {
    float q[4]{};
    return mem::SafeRead(reinterpret_cast<void*>(unit + 0x40), q, sizeof(q)) ? 2.0f * std::atan2(q[1], q[3]) : 0.0f;
}

float Wrap(float a) {
    while (a > 3.14159265f) a -= 6.2831853f;
    while (a < -3.14159265f) a += 6.2831853f;
    return a;
}

bool IsClass(uintptr_t enemy, uintptr_t vtableRva);

// Jill, in either part of her fight: uEm83, then uEm84 once Wesker has left (user, 2026-10-25: the throw never held her
// there, it was taken for another enemy). uEm84's actions are not uEm83's: found by their class names.
bool IsJillUnit(uintptr_t enemy) {
    if (IsClass(enemy, kJillVtable)) return true;
    const char* name = UnitClassName(enemy);
    return name && std::strncmp(name, "uEm84", 5) == 0;
}

// The name of an action object of a unit's table (+0x10D0 count, +0x10DC objects) after its "Act" ("" if none).
const char* ActionTail(uintptr_t unit, uint32_t action) {
    uint32_t count = 0;
    uintptr_t table = 0, object = 0;
    if (!mem::Read(unit + 0x10D0, count) || action >= count || count > 0x200 || !mem::Read(unit + 0x10DC, table) || !table ||
        !mem::Read(table + 4 * action, object) || !object)
        return "";
    const char* name = UnitClassName(object);
    const char* tail = name ? std::strstr(name, "Act") : nullptr;
    return tail ? tail + 3 : "";
}

// Jill's action by its name ("Caught" for cEm83ActCaught / cEm84ActCaught), -1 if none.
int JillAction(uintptr_t jill, const char* tail) {
    uint32_t count = 0;
    if (!mem::Read(jill + 0x10D0, count) || count > 0x200) return -1;
    for (uint32_t i = 0; i < count; ++i)
        if (std::strcmp(ActionTail(jill, i), tail) == 0) return static_cast<int>(i);
    return -1;
}

// Not to be thrown (user 2026-10-22: a throw caught a Majini on the ground): a Majini down, kneeling, falling or in our
// throw (knife.cpp EnemyIsDown, cEm10 actions), Jill knocked down (0x1B), getting up (0x21 / 0x22) or lying after a
// throw (Caught 0x27 / 0x2A); and Jill in an action the throw cannot hold her from (user, 2026-10-25: in a jump the throw
// did not hold her and killed her, held by Sheva it took both out of the room - soft locks): jumps, climbs, hanging,
// the handrail, held or holding, stripped, down, sleeping, appearing, dying.
bool CannotBeThrown(uintptr_t enemy) {
    if (enemy == g_thrownUnit.load(std::memory_order_relaxed)) return true;
    uint32_t action = 0;
    if (IsMajiniEnemy(enemy)) {
        // Its grabs stand up (Catch 0x97, DashCatch 0x98, the holds NeckHang 0x99 / BackHold 0x9B): EnemyIsDown counts
        // every action from 0x8B, so a parried grab got the knife riposte instead of the throw (user, 2026-10-30).
        if (mem::Read(enemy + 0x10E0, action) && (action == 0x97 || action == 0x98 || action == 0x99 || action == 0x9B))
            return false;
        return EnemyIsDown(enemy);
    }
    if (!IsJillUnit(enemy) || !mem::Read(enemy + 0x10E0, action)) return false;
    if (action == 0x80000000) return true;  // in a player's event (held by Sheva, a cutscene move)
    if (IsClass(enemy, kJillVtable) && (action == 0x1B || action == 0x21 || action == 0x22 || action == 0x27 || action == 0x2A))
        return true;
    const char* tail = ActionTail(enemy, action);
    for (const char* busy : { "Jump", "Climb", "Hang", "Handrail", "Caught", "Catch", "Pinion", "Strip", "KnockDown", "Getup",
                              "Sleep", "Appear", "Die", "Roll", "Sliding" })
        if (std::strstr(tail, busy)) return true;
    return false;
}

// A Majini's parasite once out ([host +0x1F9C], an enemy unit of its own on the head, user 2026-10-22: the throw took
// it instead of its Majini).
bool IsParasiteOut(uintptr_t enemy) {
    for (uintptr_t host : actors::Enemies()) {
        uintptr_t plaga = 0;
        if (host != enemy && mem::Read(host + 0x1F9C, plaga) && plaga == enemy && IsMajiniEnemy(host)) return true;
    }
    return false;
}

// The nearest living enemy within the distance (cm), its position in `at` (`throwable`: CannotBeThrown ones and the
// parasites skipped).
uintptr_t NearestEnemy(uintptr_t p, float within, float* at, bool throwable = false) {
    float pos[3]{};
    if (!mem::SafeRead(reinterpret_cast<void*>(p + 0x30), pos, sizeof(pos))) return 0;
    uintptr_t best = 0;
    float bestDist = within * within;
    for (uintptr_t e : actors::Enemies()) {
        int16_t health = 0;
        float ep[3]{};
        if (!mem::Read(e + 0x1364, health) || health <= 0 || !mem::SafeRead(reinterpret_cast<void*>(e + 0x30), ep, sizeof(ep)))
            continue;
        if (throwable && (CannotBeThrown(e) || IsParasiteOut(e))) continue;
        // Never the Ndesu nor its parasites (user, 2026-11-23: "the fight ended because I neck-broke the Ndesu" - HUNK's neck break took its
        // main plaga, out on the ground while it knelt, 15000 -> 0 at once: the Ndesu dead). Its plaga is fought by the climb (ndesu_foot.cpp).
        if (const char* name = UnitClassName(e); name && (std::strcmp(name, "uEm45") == 0 || std::strcmp(name, "uEm4502") == 0)) continue;
        const float dx = ep[0] - pos[0], dz = ep[2] - pos[2], d = dx * dx + dz * dz;
        const float up = ep[1] - pos[1];  // a flying enemy up to 4 m above him (forced_death.cpp)
        if (d < bestDist && up > -kHeight && up < (FlyingEnemy(e) ? 400.0f : kHeight)) {
            bestDist = d;
            best = e;
            for (int k = 0; k < 3; ++k) at[k] = ep[k];
        }
    }
    return best;
}

// The enemy a move from player 1 would meet (the free melee table's back-ups): the nearest within 3 m, any kind.
uintptr_t NearestTarget() {
    const uintptr_t p = actors::InGame() ? actors::Player(0) : 0;
    float at[3]{};
    return p ? NearestEnemy(p, 300.0f, at) : 0;
}

// `other`: the unit the action is about (stored in the action +0xC; 0 = the enemy itself). False when refused.
bool RequestEnemy(uintptr_t enemy, uint32_t action, uintptr_t other = 0) {
    using RequestFn = bool(__fastcall*)(void* self, void* edx, int action, int a, uintptr_t b, int c, int d);
    uintptr_t vtable = 0, fn = 0;
    if (!mem::Read(enemy, vtable) || !mem::Read(vtable + 0xDC, fn) || !fn) return false;
    __try {
        return reinterpret_cast<RequestFn>(fn)(reinterpret_cast<void*>(enemy), nullptr, static_cast<int>(action), 1, other,
                                               -1, 0);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool IsClass(uintptr_t enemy, uintptr_t vtableRva) {
    uintptr_t vtable = 0;
    return mem::Read(enemy, vtable) && vtable == reinterpret_cast<uintptr_t>(mem::Rva(vtableRva));
}

// true = it reacted (or was already dead).
bool ReactInPlace(uintptr_t p, uintptr_t enemy, int reaction, bool killHere);  // below

void DieLying(uintptr_t unit, const char* why);  // below
std::atomic<uintptr_t> g_pairDying{ 0 };          // killed in a pair: its corpse still playing the pair's side

// The played character's effort at a trainer move's blow and a dodge's start (user, 2026-10-31: "the character's grunts on
// the trainer's moves", then "no effort sound": the game's Unit::PlaySe of request 66 was too faint, as the guard's
// grunts): parry.cpp plays one take of his own request 66 from the extracted waves. "Cris d'effort sur les mouvements du
// trainer" (on by default): its volume, 0 = off.
std::atomic<float> g_gruntGain{ 0.3f };

// Unit::PlaySe (RVA 0x7570E0, thiscall(id, const float* position)): a request of the unit's own se bank (+0x1454).
void PlayUnitSound(uintptr_t unit, int id, const float* at) {
    using PlaySeFn = void(__fastcall*)(void* unit, void* edx, int id, const float* position);
    __try {
        reinterpret_cast<PlaySeFn>(mem::Rva(0x7570E0))(reinterpret_cast<void*>(unit), nullptr, id, at);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

// The knife's hit on an enemy as the game plays it (user, 2026-11-10: "a knife's sound, not a blow's"; the sound log of the knife
// aim's slashes on a Majini: at their hit frame 14, se_wp01 1 by player 1 - the blade's swing, which the RE6 knife moves' motions
// already ask - and se_em10 251 by the Majini, its flesh hit): request 251 of the enemy's own bank, `height` cm above its origin.
void PlayKnifeHit(uintptr_t enemy, float height) {
    float at[3]{};
    if (!enemy || !mem::SafeRead(reinterpret_cast<void*>(enemy + 0x30), at, sizeof(at))) return;
    at[1] += height;
    PlayUnitSound(enemy, 251, at);
}

void PlayMoveGrunt(uintptr_t p) {
    const float gain = g_gruntGain.load(std::memory_order_relaxed);
    if (p && gain > 0.0f) PlayEffortGrunt(gain);
}

// The native sounds of a trainer move's blow (user, 2026-10-31: "a kick of Jill's boss must make the impact sounds of a
// native kick of Jill's, Wesker's of his"; the sound request log the same day): at the hit, as the game's moves play them
// from the character's own bank, package 0 - 56 then 60 / 61 for a kick (Arm Back), 56 then 42 / 43 for a punch (Arm
// Front) - Wesker's bank for his moves, Jill's for hers, the played character's otherwise. HUNK's neck break: Chris's
// neck break crack (64 / 65 of se_pl00, played on its victim at frame 88) and a Majini's own groan there (its bank's
// 379, through Unit::PlaySe). Leon's knife slashes: none (the knife's own hit).
void PlayMoveImpact(const CombatMove& move, uintptr_t enemy) {
    const float gain = g_gruntGain.load(std::memory_order_relaxed);
    if (gain <= 0.0f || move.reaction == Reaction::ReculLeg) return;
    if (move.victim == 2) {
        PlayMoveSound("se_pl00", 64, gain);
        PlayMoveSound("se_pl00", 65, gain);
        float at[3]{};
        if (IsMajiniEnemy(enemy) && mem::SafeRead(reinterpret_cast<void*>(enemy + 0x30), at, sizeof(at))) {
            at[1] += 140.0f;  // its head
            PlayUnitSound(enemy, 379, at);
        }
        return;
    }
    const int bank = move.bank;
    // A player's own blow of the Wesker fight (em80_pl: Chris's combo blows, Sheva's kicks): the player's own sounds; a punch but hers.
    const bool ownBlow = bank == kWeskerPlayerBank;
    const bool chrisCombo = ownBlow && std::strstr(move.id, "sheva") == nullptr;
    const char* style = ownBlow ? ""
                        : bank == kWeskerBank || bank == kWeskerPlayerBank || std::strncmp(move.id, "melee.free_wesker4", 18) == 0
                            ? "se_pl03"
                        : bank == kJillBank || bank == kJill2ActBank || bank == kJill2AtkBank || bank == kJill2NmlBank ||
                                  bank == kJill1ActBank
                            ? "se_pl02"
                            : "";
    const bool punch = chrisCombo || std::strstr(move.id, "palm") != nullptr || std::strstr(move.id, "_tag_") != nullptr ||
                       std::strstr(move.id, "counter_leap") != nullptr;  // RE6's counter: a punch (with the gun, its stock)
    PlayMoveSound(style, 56, gain);
    PlayMoveSound(style, punch ? 42 : 60, gain);
    PlayMoveSound(style, punch ? 43 : 61, gain);
}

// An RE4 pair's side killed at the pair's blow: dead at once in its own death action (a Majini's DeadFaceUp 0x8D /
// DeadFaceDown 0x8E as the pair ends, a puppet's Die), whose first motion is the pair's side from its frame now
// (PairCorpseMotion): the corpse ends the fall the pair plays, kept out of the collisions until then (TickThrown).
int PlayerActionNamed(uintptr_t p, const char* name);  // below
bool Re9WallKick(const char* id);                       // below
uint32_t PairSideMotion(uintptr_t enemy, int victim);  // below
void SetPairLockVictim(uintptr_t enemy, int victim);   // below: the pair lock's root travel from that side on
void KillPairVictim(uintptr_t enemy, const CombatMove& move) {
    float frame = 0.0f;
    mem::Read(enemy + 0x398, frame);
    const DWORD now = GetTickCount();
    g_pairCorpseFrame = frame;
    g_pairCorpseTick = now ? now : 1;
    g_pairCorpseVictim = move.victim;
    // RE9's wall kicks: the zombie's "_die" side from here (the same kick to its end, then its fall; the "_down" one stays standing).
    if (Re9WallKick(move.id)) {
        if (const uint32_t die = PairSideMotion(enemy, move.victim + 1)) {
            g_pairMotion = die;
            g_thrownMotion = die;
            g_pairMotionVictim = move.victim + 1;
            g_pairCorpseVictim = move.victim + 1;
            SetPairLockVictim(enemy, move.victim + 1);
            if (g_standingPair.load() == enemy) g_standingPair = 0;
            LOG("wesker moves: %s kills %08X: its \"_die\" side %X (slot %d) from frame %.0f", move.name, static_cast<unsigned>(enemy), die,
                move.victim + 1, frame);
        }
    }
    g_pairCorpse = enemy;
    g_pairDying = enemy;
    g_pairVictim = 0;  // the corpse keeps the pair's last pose: nothing to put under it
    bool asked = false;
    if (IsMajiniEnemy(enemy)) {
        asked = RequestEnemy(enemy, PairEndsFaceDown(move.victim) ? 0x8E : 0x8D);
    } else if (enemy == g_puppet.load() && g_puppetClass.load()) {
        const int die = g_puppetClass.load()->die;
        DieLying(enemy, "killed by an RE4 pair");  // its lying motion: the pair's side (kPuppetMotions[1])
        g_puppetOwn = true;
        asked = RequestEnemy(enemy, static_cast<uint32_t>(die));
        g_puppetOwn = false;
    }
    LOG("wesker moves: %s kills %08X at its frame %.0f (its death %s)", move.name, static_cast<unsigned>(enemy), frame,
        asked ? "asked" : "refused");
}

// The leaping enemies (user, 2026-11-09: RE6's counter for them): dogs (uEm30), lickers (uEm32), spider parasites (uEm0b), flying
// parasites (Kipepeo, uEm0c). Their reaction to the trainer's blows, chosen by their actions' names (their tables were not read yet:
// none of them in the stage of the day): a spider falls as at the end of its hold (AtkCatchEnd, the parry's), the others their
// strongest hit reaction found (DmgBlow, Blow, DmgFly, DmgBig, DmgL, DmgS, Dmg); killed, their own death (as forced_death.cpp
// DeathAction: Die, DieLie, another Die not bomb / ice / fire). The Kipepeo alive keeps knife.cpp's (FlyingParasiteReact).
bool LeapEnemy(uintptr_t enemy) {
    const char* cls = enemy ? UnitClassName(enemy) : nullptr;
    if (!cls) return false;
    for (const char* leaper : { "uEm30", "uEm31", "uEm32", "uEm0b", "uEm0c" })
        if (std::strcmp(cls, leaper) == 0) return true;
    return false;
}

int ActionStartingWith(uintptr_t unit, std::initializer_list<const char*> names) {
    uint32_t count = 0;
    if (!mem::Read(unit + 0x10D0, count) || count > 0x200) return -1;
    for (const char* name : names)
        for (uint32_t i = 0; i < count; ++i)
            if (std::strncmp(ActionTail(unit, i), name, std::strlen(name)) == 0) return static_cast<int>(i);
    return -1;
}

int OwnDeathAction(uintptr_t unit) {
    uint32_t count = 0;
    if (!mem::Read(unit + 0x10D0, count) || count > 0x200) return -1;
    int lying = -1, other = -1;
    for (uint32_t i = 0; i < count; ++i) {
        const char* tail = ActionTail(unit, i);
        if (std::strncmp(tail, "Die", 3) != 0) continue;
        if (std::strcmp(tail, "Die") == 0) return static_cast<int>(i);
        if (lying < 0 && std::strncmp(tail, "DieLie", 6) == 0) lying = static_cast<int>(i);
        if (other < 0 && !std::strstr(tail, "Bomb") && !std::strstr(tail, "Ice") && !std::strstr(tail, "Fire")) other = static_cast<int>(i);
    }
    return lying >= 0 ? lying : other;
}

// The RE6 melee's reactions on a Majini (user, 2026-11-09: "the first blow plays a hit received without a prompt; the second, stronger,
// opens a prompt I choose; either one on an enemy already staggered (by a slide...) opens a finisher"; the back elbow "a reaction I
// choose, kneel + Finisher by default"; the sprint attack pushes the enemy back with a chosen prompt; the blow without stamina "no
// prompt, a hit received to interrupt"). ForceMajiniState's states, chosen in Mêlée libre > RE6 (commun): the second blow (10 arm hit +
// Arm), a staggered Majini (18 kneel + Finisher), the elbow (18), the sprint attack (5 recoil + Arm). The first Majini of a blow only
// (the arm prompts follow one enemy), the others a flinch; one lying only takes the damage.
std::atomic<int> g_re6MeleeState[4] = { 10, 18, 18, 5 };

bool Re6Staggered(uintptr_t enemy);  // below: a stagger that opens melee (not the first blow's flinch)

bool Re6MeleeReaction(uintptr_t enemy, Reaction reaction) {
    if (reaction == Reaction::Re6Counter) return ForceMajiniState(enemy, Re6ParryStateNow()) || MajiniFlinch(enemy);
    if (EnemyOnGround(enemy)) return true;
    uint32_t action = 0;
    mem::Read(enemy + 0x10E0, action);
    // The first blow's own flinch is no stagger (user, 2026-11-09: "the second attack must always open the Arm Front": it found the
    // first one's flinch and gave the staggered state); the second blow always its chosen state.
    const bool staggered = reaction != Reaction::Re6Strong && Re6Staggered(enemy);
    if (reaction == Reaction::Re6Tired || g_active.hits > 1 || (reaction == Reaction::Re6Light && !staggered)) return MajiniFlinch(enemy);
    int state = staggered                         ? g_re6MeleeState[1].load()
                : reaction == Reaction::Re6Elbow  ? g_re6MeleeState[2].load()
                : reaction == Reaction::Re6Sprint ? g_re6MeleeState[3].load()
                                                  : g_re6MeleeState[0].load();
    state = std::clamp(state, 0, 19);
    constexpr int kStumbleOfArm[5] = { 1, 5, 7, 8, 4 };  // a chosen arm hit on one already in it: the stumble, same prompts
    if (action == 0x6E && state >= 9 && state <= 13) state = kStumbleOfArm[state - 9];
    const bool forced = ForceMajiniState(enemy, state);
    LOG("re6 melee: %08X %s (action %02X): state %d %s", static_cast<unsigned>(enemy), staggered ? "staggered" : "standing", action,
        state, forced ? "forced" : "refused");
    return forced || MajiniFlinch(enemy);
}

bool LeapReaction(uintptr_t enemy, bool alive) {
    const char* cls = UnitClassName(enemy);
    // A licker killed dies its own way (user, 2026-11-16: "a licker is invisible in front of me, I was clawed and grabbed by nothing"):
    // its Die 0x3E asked at 0 health (the RE6 counter, in its AtkUpper jump) played and faded it, then its AI went on at 0 health,
    // invisible, every hit ignored - the evening before's "20 shells and it stood". Its natural death is its blow-off at 0 health, then
    // its AI asks its Die (seen: DmgBlown 0x30 -> Die 0x3F by the AI dispatcher RVA 0x6753E7): its blow-off, as alive.
    const bool licker = cls && std::strcmp(cls, "uEm32") == 0;
    const int action = !alive && !licker                         ? OwnDeathAction(enemy)
                       : cls && std::strcmp(cls, "uEm0b") == 0 ? ActionStartingWith(enemy, { "AtkCatchEnd" })
                       : ActionStartingWith(enemy, { "DmgBlow", "Blow", "DmgFly", "DmgBig", "DmgL", "DmgS", "Dmg" });
    const bool asked = action >= 0 && RequestEnemy(enemy, static_cast<uint32_t>(action));
    LOG("wesker moves: leaping enemy %s %08X %s: %s %X %s", cls ? cls : "?", static_cast<unsigned>(enemy), alive ? "hit" : "killed",
        action >= 0 ? ActionTail(enemy, static_cast<uint32_t>(action)) : "(no action found)", action, asked ? "asked" : "refused");
    return asked;
}

// A leaping enemy at 0 health back in its AI (above: the invisible licker; and any other way its health reached 0 out of the game's
// damage): in an action that is no reaction nor death for 0.4 s, its death reaction again (LeapReaction), once a second, three times.
void TickLeapZombies() {
    struct Seen {
        uintptr_t unit;
        DWORD since;
        DWORD asked;
        int tries;
    };
    static std::vector<Seen> seen;  // render thread
    if (!actors::InGame()) {
        seen.clear();
        return;
    }
    const DWORD now = GetTickCount();
    const std::vector<uintptr_t> live = actors::Enemies();
    std::erase_if(seen, [&](const Seen& s) { return std::find(live.begin(), live.end(), s.unit) == live.end(); });
    for (uintptr_t e : live) {
        int16_t health = 1;
        uint32_t action = 0, count = 0;
        if (!mem::Read(e + 0x1364, health) || health > 0) {
            std::erase_if(seen, [e](const Seen& s) { return s.unit == e; });
            continue;
        }
        const char* tail = mem::Read(e + 0x10E0, action) && mem::Read(e + 0x10D0, count) && action < count && count < 0x200
                               ? ActionTail(e, action)
                               : "";
        const bool zombie = tail[0] && std::strncmp(tail, "Dmg", 3) != 0 && std::strncmp(tail, "Die", 3) != 0 && !std::strstr(tail, "Fall") &&
                            !std::strstr(tail, "Invalid") && !std::strstr(tail, "Erase") && LeapEnemy(e);
        auto it = std::find_if(seen.begin(), seen.end(), [e](const Seen& s) { return s.unit == e; });
        if (!zombie) {
            if (it != seen.end()) it->since = now;
            continue;
        }
        if (it == seen.end()) {
            seen.push_back({ e, now, 0, 0 });
            continue;
        }
        if (now - it->since < 400 || it->tries >= 3 || (it->asked && now - it->asked < 1000)) continue;
        it->asked = now ? now : 1;
        ++it->tries;
        LOG("wesker moves: the leaping %s %08X at 0 health in %s (its AI back): its death again (try %d)", UnitClassName(e),
            static_cast<unsigned>(e), tail, it->tries);
        LeapReaction(e, false);
    }
}

// The RE6 slide's blow (user, 2026-11-09: "the RE6 slide must deal small damage, like the Arm Front, and give the enemies two reactions: a
// normal enemy plays a hit on the body and the prompt chosen by a dropdown appears; an enemy already staggered (by a quick shot, a shot that
// staggers or a combo with Arm Front) gets a prompt towards another action, chosen too; Arm Front by default, Finisher for the second"; "no
// option, it is part of the RE6 slide"; then "let me choose the Majini's reaction too, as for the parry: open to the finisher, on its knees as
// after a leg shot, as RE6's enemies"). The trainer blow method (TickSlideBlow): Chris's Arm Front power (his hook, 300), a kick's impact, its
// own hit list per slide. The reaction (Strike, Reaction::Slide): the first Majini it hits in a slide gets the chosen ForceMajiniState state (the
// parry's list and the kneels 14..18; by default the arm hit + Arm, the kneel + Finisher); a chosen arm hit on one already in it becomes the
// stumble with the same prompts (its prompts are opened by the trainer once it starts); the others a flinch; one lying only takes the damage.
const CombatMove kSlideBlow = { "melee.free_re6_slide", "Glissade (RE6)", kRe6EvadeBank, 4, 300, Reaction::Slide, 1.0f, 0.0f, false, false };
std::atomic<int> g_slideState[2] = { 10, 18 };  // normal / staggered enemy: ForceMajiniState's state (10 arm hit + Arm, 18 kneel + Finisher)
struct SlideBlow {
    ULONGLONG seen = 0;  // a slide seen playing (whole body or under the aim) at that time
    bool swung = false;  // its grunt played
    bool prompted = false;  // a Majini got its prompt
    uintptr_t hit[16] = {};
    int hits = 0;
};
SlideBlow g_slideBlow;  // render thread

bool SlideReaction(uintptr_t enemy) {
    uint32_t action = 0;
    mem::Read(enemy + 0x10E0, action);
    if (EnemyOnGround(enemy)) {
        LOG("re6 slide: %08X lying (action %02X), the damage only", static_cast<unsigned>(enemy), action);
        return true;
    }
    if (g_slideBlow.prompted) return MajiniFlinch(enemy);
    const bool staggered = Re6Staggered(enemy);  // a flinch (DmgHead without prompt) is none
    int state = std::clamp(g_slideState[staggered ? 1 : 0].load(std::memory_order_relaxed), 0, 19);
    // The arm hit's prompts are opened by the trainer once it starts: on one already in it, the stumble with the same prompts.
    constexpr int kStumbleOfArm[5] = { 1, 5, 7, 8, 4 };
    if (action == 0x6E && state >= 9 && state <= 13) state = kStumbleOfArm[state - 9];
    g_slideBlow.prompted = ForceMajiniState(enemy, state);
    LOG("re6 slide: %08X %s (action %02X): state %d %s", static_cast<unsigned>(enemy), staggered ? "staggered" : "normal", action, state,
        g_slideBlow.prompted ? "forced" : "refused");
    return g_slideBlow.prompted || MajiniFlinch(enemy);
}

void EndPairForBlowOff(uintptr_t enemy);  // below
bool LedgeKickFall(uintptr_t enemy, int16_t left);  // below: the kick into the void's blow
float g_blowDir[2] = {};  // render thread: EndPairForBlowOff's throw direction (world, unit)
bool g_blowDirOk = false;

// RE9's gun finishers: Leon's shot frame in each (the zombie's head jolts there), -1 for every other move.
float GunFinisherShotFrame(const char* id) {
    if (std::strncmp(id, "melee.free_re9_gun_", 19) != 0) return -1.0f;
    return std::strcmp(id + 19, "handgun") == 0 ? 58.0f : std::strcmp(id + 19, "two_handed") == 0 ? 54.0f : 69.0f;
}

bool Strike(uintptr_t p, uintptr_t enemy, const CombatMove& move) {
    int16_t health = 0;
    if (!mem::Read(enemy + 0x1364, health) || health <= 0) return true;
    const bool blowOff = move.victim >= 0 && Re6PairBlowsOff(move.id) && enemy == g_thrownUnit.load(std::memory_order_relaxed) &&
                         IsMajiniEnemy(enemy);
    if (blowOff) EndPairForBlowOff(enemy);  // Re6PairBlowsOff: the game's blow-off from here
    // The free melee table (melee_tuning.cpp): its damage, critical, one-hit kill and reaction (Jill's second throw: its
    // catch takes the throw's). A critical replays the game's head blow on a Majini that has one, which it kills; x5
    // damage on the others.
    MoveTuning tuning;
    const bool tuned = GetMoveTuning(&move == &kCombat[kThrow2Catch]            ? kCombat[kThrow2Move].id
                                     : g_active.move == &move && g_active.tuning ? g_active.tuning
                                                                                 : move.id,
                                     tuning) &&
                       !tuning.HitsDefault();
    int moveDamage = move.damage;
    // RE9's wall executions (user, 2026-11-17: "the animations that blow the head up are for a lethal blow, those that do not for an enemy
    // that survives, open to the finisher; never a stamp the enemy survives nor a pin that kills it"): the kick (Re9WallKick) leaves it 1
    // health at least, no critical; the stamps hurt it without killing at their first blow and kill it at their last (window 2), its head
    // blown at the impact (QueueHeadBlow).
    const bool re9Kick = Re9WallKick(move.id), re9Stamp = Re9WallMiddleBlow(move.id) >= 0;
    const bool re9Kill = re9Stamp && g_active.window == 2;
    const bool gunShot = GunFinisherShotFrame(move.id) >= 0.0f;  // RE9's gun finishers: the shot kills, its head blown
    // RE9's axe kills: no damage at the chop, all of it at the pull-out, its head blown if it dies (the rows' comment).
    const bool axeStage = AxeTwoStageMove(move.id);
    const bool axePull = axeStage && g_active.window == 2;
    if (axeStage && !axePull) moveDamage = 0;
    if (re9Kick) {  // the one row's damage ("Exécution contre un mur (RE9)")
        bool kill = false;
        moveDamage = Re9WallDamage(kill);
    }
    if (tuned && moveDamage > 0 && !gunShot) {
        moveDamage = static_cast<int>(static_cast<float>(moveDamage) * tuning.damage + 0.5f);
        // A pair's victim: its head blown when it hits the floor (QueueHeadBlow's onGround; user, 2026-11-10, Chris's RE6 Head Flash).
        // Only the throws (user, 2026-11-11: "the head must blow up on the floor for the throws, as Chris's Head Flash; for the blows,
        // at the impact" - the armed-zombie counters and the steal had it at the fall): the Head Flashes, Jake's Grounds, the suplex,
        // Josh's Finisher Front and Jill's throws on the floor; every other pair (Leg Backs, counters, the neck break...) at the blow.
        const bool pairThrow = move.reaction == Reaction::Thrown || std::strstr(move.id, "head_flash") != nullptr ||
                               std::strstr(move.id, "jake_ground") != nullptr || std::strstr(move.id, "suplex") != nullptr ||
                               std::strcmp(move.id, "melee.free_josh_counter") == 0;
        if (!re9Kick && !re9Stamp && tuning.critical >= 0.0f && RollPercent(tuning.critical))
            moveDamage = QueueHeadBlow(enemy, move.victim >= 0 && pairThrow) ? health : moveDamage * 5;
        if (tuning.kill && !re9Kick && !re9Stamp) moveDamage = health;
        moveDamage = std::clamp(moveDamage, 0, 32767);
    }
    // "Exécutions contre un mur ou une barrière : coup critique à 100 %" (swaps.cpp, per character): RE6's wall / table / barrier
    // executions always critical whatever their rows (RE9's are its killing stamps: Re9WallDamage).
    if (EnvCriticalForced() && EnvCriticalMove(move.id) && moveDamage > 0 && moveDamage < health)
        moveDamage = QueueHeadBlow(enemy, false) ? health : std::clamp(moveDamage * 5, 0, 32767);
    if (axePull && moveDamage >= health) {
        const bool blown = QueueHeadBlow(enemy, false);
        moveDamage = health;
        LOG("wesker moves: %s: the axe pulled out of %08X kills it%s", move.name, static_cast<unsigned>(enemy), blown ? ", its head blown" : " (no head blow)");
    }
    if (re9Kill || gunShot) {
        const bool blown = QueueHeadBlow(enemy, false);
        moveDamage = health;
        LOG("wesker moves: %s's last blow kills %08X%s", move.name, static_cast<unsigned>(enemy), blown ? ", its head blown" : " (no head blow)");
    }
    // "Corps à corps libre : le device de Jill au lieu de sa vie" (jill_device.cpp, user 2026-10-26): her health kept.
    const int device = moveDamage > 0 ? JillDeviceMeleeDamage(enemy) : 0;
    if (device) DamageJillDevice(enemy, device, move.name);
    const bool kept = device || JillKeepsHealth(enemy);
    if (enemy == g_jillVictim.load(std::memory_order_relaxed)) {  // in Chris's side of her throw: no reaction of hers
        const int16_t left = kept ? health : static_cast<int16_t>(health > moveDamage ? health - moveDamage : 1);
        mem::Write(enemy + 0x1364, left);
        LOG("wesker moves: %s hits Jill %08X: health %d -> %d", move.name, static_cast<unsigned>(enemy), health, left);
        return true;
    }
    const int16_t damage = LinWeskerDamage(enemy, static_cast<int16_t>(moveDamage));
    int16_t left = WeskerKeepsHealth(enemy) || kept ? health : static_cast<int16_t>(health > damage ? health - damage : 0);
    // Never Jill's last health point (user, 2026-10-25: at 0 from these moves she fought on, no more hit by them - the
    // trainer skips enemies at 0 - nor in the state the game's own damage takes her to): the game's damage ends her.
    if (left < 1 && IsJillUnit(enemy)) left = 1;
    if (left < 1 && (re9Kick || (re9Stamp && !re9Kill))) left = 1;  // RE9's wall: a pin survives, a stamp kills only at its last blow
    const bool thrown =
        (move.reaction == Reaction::Thrown || move.victim >= 0) && enemy == g_thrownUnit.load(std::memory_order_relaxed);
    // No death of his in these fights (the final one ends by its own events).
    const bool wesker =
        IsClass(enemy, kWeskerVtable) || IsClass(enemy, kFinalWeskerVtable) || IsClass(enemy, kLinWeskerVtable);
    if (thrown && !left && wesker) left = 1;
    if (tuned && !left && wesker) left = 1;  // the table's kill leaves him 1 health, as the neck break
    // An RE4 pair kills at its blow (user, 2026-10-31: "Chris's neck break kills the enemy when the neck turns, then the
    // dead enemy falls; HUNK's dies after its fall, much less natural, the parasites above all"): dead now, its death
    // action going on with the pair's side as its corpse (KillPairVictim).
    const bool pairKill = thrown && !left && move.victim >= 0 && !Re6PairTakesOff(move.id) && !Re6PairFallsOff(move.id);  // when it lands
    if (!left) NoteTrainerMeleeKill(enemy);  // its Mercenaries time bonus, as a native bare-hand kill's
    // A lethal throw kills once the enemy lies (TickThrown): at 0 health in the air it stood up to die as if shot.
    if (thrown && !left && !pairKill) g_thrownLethal = true;
    mem::Write(enemy + 0x1364, thrown && !left && !pairKill ? static_cast<int16_t>(1) : left);
    if (pairKill) KillPairVictim(enemy, move);
    uint8_t pad = 0;
    if (mem::Read(p + 0x2D9C, pad)) mem::Write<int32_t>(enemy + 0x136C, pad);
    bool reacted = false;
    if (thrown) {
        reacted = true;  // already thrown: its action ends lying
    } else if (blowOff) {
        // Always the straight one (user, 2026-11-10: "it must always be the right one, not random"), along RE6's throw (user: "sometimes it
        // does not go the right way: I throw it towards a door and it flies to the right" - it was blown away from player 1, and Sherry
        // swings it round her: RE6 throws it straight ahead of her, its root's travel): faced against that way (a front hit, no turning
        // round), its flights made 0x52A / 0x52B (WeskerMoveMotion).
        float at[3]{}, me[3]{};
        reacted = false;
        if (mem::SafeRead(reinterpret_cast<void*>(enemy + 0x30), at, sizeof(at)) && mem::SafeRead(reinterpret_cast<void*>(p + 0x30), me, sizeof(me))) {
            float dx = g_blowDir[0], dz = g_blowDir[1];
            if (!g_blowDirOk) {  // no travel known: away from player 1
                const float len = std::max(1.0f, std::hypot(at[0] - me[0], at[2] - me[2]));
                dx = (at[0] - me[0]) / len, dz = (at[2] - me[2]) / len;
            }
            const float back = std::atan2(-dx, -dz);
            const float quat[4] = { 0.0f, std::sin(back * 0.5f), 0.0f, std::cos(back * 0.5f) };
            mem::SafeWrite(reinterpret_cast<void*>(enemy + 0x40), quat, sizeof(quat));
            const float from[3] = { at[0] - dx * 100.0f, at[1], at[2] - dz * 100.0f };
            const DWORD now = GetTickCount();
            g_straightBlowTick = now ? now : 1;
            g_straightBlowUnit = enemy;
            reacted = MajiniBlowOffFrom(enemy, from, 1);
            LOG("wesker moves: %08X blown off along the throw (%.2f %.2f)%s", static_cast<unsigned>(enemy), dx, dz,
                g_blowDirOk ? "" : " (away from player 1)");
        }
    } else if (&move == &kCombat[kLedgeKickMove] && IsMajiniEnemy(enemy) && LedgeKickFall(enemy, left)) {
        reacted = true;  // the kick into the void: over the edge, dead when it lands
    } else if (left > 0 && FlyingParasiteReact(enemy, move.name)) {
        reacted = true;  // a flying parasite (Kipepeo): it lets go of a player it holds, else it is blown away
    } else if (left > 0 && (move.reaction == Reaction::Re6Light || move.reaction == Reaction::Re6Strong || move.reaction == Reaction::Re6Elbow ||
                            move.reaction == Reaction::Re6Sprint || move.reaction == Reaction::Re6Tired) &&
               !(IsMajiniEnemy(enemy) && !BigEnemyClass(enemy))) {
        // RE6's series blows (the two of each character's series, the two-handed weapon's, the sprint's, the elbows, the tired one) make only
        // the ordinary Majini react (user, 2026-11-11: "they should not make the Executioner, the giant Majini or the other special enemies
        // react: only the normal Majini"): the damage alone on the others; a killing one keeps its reaction (below), so that it dies.
        reacted = true;
        LOG("wesker moves: %s on the special enemy %s %08X: damage only", move.name, UnitClassName(enemy), static_cast<unsigned>(enemy));
    } else if (tuned && tuning.reaction != kReactionGame && move.reaction != Reaction::Thrown &&
               !(left <= 0 && IsMajiniEnemy(enemy) && !EnemyOnGround(enemy) &&
                 (move.reaction == Reaction::Slide || move.reaction == Reaction::Recoil || move.reaction == Reaction::Re6Light ||
                  move.reaction == Reaction::Re6Strong || move.reaction == Reaction::Re6Elbow || move.reaction == Reaction::Re6Sprint ||
                  move.reaction == Reaction::Re6Tired || move.reaction == Reaction::Re6Trip || move.reaction == Reaction::Re6Counter))) {
        // A killing series blow flies whatever the table's reaction (user, 2026-12-01: "the combo's first four blows should send the
        // enemy flying when the blow is lethal; now it steps back and dies on the spot" - its row set to "Sursaut" died in place): below.
        reacted = ReactInPlace(p, enemy, tuning.reaction, true);
    } else if (IsMajiniEnemy(enemy)) {
        if (move.reaction == Reaction::ReculLeg) reacted = left > 0 ? ForceMajiniState(enemy, 7) : MajiniDieNow(enemy);
        // A killing RE6 blow (user, 2026-11-09: "they play the normal reaction then die seconds later: as the counter, flying away when
        // they die, the right reaction when they survive"): a standing Majini blown off (dead when it lands), one lying dies there.
        else if (left <= 0 && (move.reaction == Reaction::Slide || move.reaction == Reaction::Recoil ||
                               move.reaction == Reaction::Re6Light || move.reaction == Reaction::Re6Strong ||
                               move.reaction == Reaction::Re6Elbow || move.reaction == Reaction::Re6Sprint ||
                               move.reaction == Reaction::Re6Tired || move.reaction == Reaction::Re6Trip ||
                               move.reaction == Reaction::Re6Counter))
            reacted = EnemyOnGround(enemy) ? MajiniDieNow(enemy) : MajiniBlowOff(enemy, p);
        else if (move.reaction == Reaction::Slide) reacted = left > 0 ? SlideReaction(enemy) : MajiniDieNow(enemy);
        else if (move.reaction == Reaction::Recoil) reacted = left > 0 ? ForceMajiniState(enemy, 1) : MajiniDieNow(enemy);  // an Arm Front's
        else if (move.reaction == Reaction::Re6Light || move.reaction == Reaction::Re6Strong || move.reaction == Reaction::Re6Elbow ||
                 move.reaction == Reaction::Re6Sprint || move.reaction == Reaction::Re6Tired)
            reacted = left > 0 ? Re6MeleeReaction(enemy, move.reaction) : MajiniDieNow(enemy);
        else if (move.reaction == Reaction::Re6Counter) reacted = left > 0 ? Re6MeleeReaction(enemy, move.reaction) : MajiniBlowOff(enemy, p);
        else if (move.reaction == Reaction::Re6Trip) reacted = left > 0 ? ForceMajiniState(enemy, 19) : MajiniDieNow(enemy);
        // A Ground: lying, its hit on the ground (DmgAtFaceUp 0x82 / DmgAtFaceDown 0x83), killed its death lying; standing, a flinch.
        else if (move.reaction == Reaction::Ground)
            reacted = left <= 0                ? MajiniDieNow(enemy)
                      : EnemyOnGround(enemy) ? RequestEnemy(enemy, LyingFaceDown(enemy) ? 0x83 : 0x82)
                                             : MajiniFlinch(enemy);
        else reacted = MajiniBlowOff(enemy, p);
    } else if (IsClass(enemy, kJillVtable)) {
        reacted = RequestEnemy(enemy, move.reaction == Reaction::KnockDown || move.reaction == Reaction::Thrown ? 0x1B : 0x19);
    } else if (IsJillUnit(enemy)) {  // uEm84: the same reactions by name
        const int reaction =
            JillAction(enemy, move.reaction == Reaction::KnockDown || move.reaction == Reaction::Thrown ? "DmgKnockDown" : "DmgBlowL");
        reacted = reaction >= 0 && RequestEnemy(enemy, static_cast<uint32_t>(reaction));
    } else if (wesker) {  // the final and the DLC's ignored the free melee (user, 2026-10-26): DmgS as uEm80
        reacted = RequestEnemy(enemy, 0x58);
    } else if (IsClass(enemy, kReaperVtable)) {
        // The Reaper (uEm34): Blown 0x21 for the blows that throw down, Damage 0x18 for the others.
        reacted = RequestEnemy(enemy, move.reaction == Reaction::ReculLeg ? 0x18 : 0x21);
    } else if (IsClass(enemy, kExecutionerClass) || IsClass(enemy, kNightmareExecutionerClass)) {
        // The Executioner ignored Wesker's kicks (user, 2026-10-23): its hit reaction cEm20ActDmg 0x1D, kneeling
        // (DmgKneelDown 0x1C) under the sweep.
        reacted = RequestEnemy(enemy, move.reaction == Reaction::KnockDown ? 0x1C : 0x1D);
    } else if (IsClass(enemy, kChainsawClass)) {
        // The chainsaw Majini (uEm22): its hit reaction cEm22ActDmg 0x17, its leg stagger 0x1A under the sweep.
        reacted = RequestEnemy(enemy, move.reaction == Reaction::KnockDown ? 0x1A : 0x17);
    } else if (LeapEnemy(enemy)) {
        reacted = LeapReaction(enemy, left > 0);
    }
    if (reacted && !thrown && IsJillUnit(enemy)) {  // her getup after it (JillGetupRequest)
        const DWORD tick = GetTickCount();
        g_jillKnockedTick = tick ? tick : 1;
        g_jillKnocked = enemy;
    }
    LOG("wesker moves: %s hits %08X: health %d -> %d%s", move.name, static_cast<unsigned>(enemy), health, left,
        reacted ? "" : " (no reaction for this enemy)");
    return reacted;
}

// A unit's collision (its object +0x1944, flag 0x400), as cEm83ActCaught's init (off) and exit (back).
void CollisionOff(uintptr_t unit) {
    __try {
        reinterpret_cast<void(__fastcall*)(void*, void*, int)>(mem::Rva(0x44D2A0))(reinterpret_cast<void*>(unit), nullptr, 0);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

void CollisionBack(uintptr_t unit) {
    __try {
        if (!reinterpret_cast<bool(__fastcall*)(void*, void*)>(mem::Rva(0x44D310))(reinterpret_cast<void*>(unit), nullptr)) {
            reinterpret_cast<void(__fastcall*)(void*, void*, int)>(mem::Rva(0x44D2A0))(reinterpret_cast<void*>(unit), nullptr, 1);
            reinterpret_cast<void(__fastcall*)(void*, void*)>(mem::Rva(0x44D2D0))(reinterpret_cast<void*>(unit), nullptr);
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

// The thrown Majini's collision and speed back, its death if the throw killed it (`alive`: still in the enemy list).
void ReleaseThrown(bool alive) {
    const uintptr_t e = g_thrownUnit.load(std::memory_order_relaxed);
    if (e && alive) {
        CollisionBack(e);
        if (g_thrownSpeed > 0) mem::Write(e + actors::off::Speed, g_thrownSpeed);
        // Jill's thrown motion ends on the back (user: "always on their back"): dead where it lies DeadFaceUp 0x8D
        // (user-verified). Alive it keeps the game's RiseFaceDown 0x6B, which lets it lie a while (user: RiseFaceUp
        // 0x6A stood it up at once, no finisher on the ground).
        uint32_t action = 0;
        mem::Read(e + 0x10E0, action);
        if (g_thrownLethal) {
            // An RE4 pair's side may end face down (DeadFaceDown 0x8E then, its own motion; FaceUpTwin leaves it).
            const bool faceDown = LyingFaceDown(e);
            mem::Write<int16_t>(e + 0x1364, 0);
            RequestEnemy(e, faceDown ? 0x8E : 0x8D);
            LOG("wesker moves: thrown Majini %08X killed lying on its %s (action was %X)", static_cast<unsigned>(e),
                faceDown ? "belly" : "back", action);
        }
    }
    g_thrownSpeed = 0.0f;
    g_thrownLethal = false;
    g_thrownUnit = 0;
}

void EndPuppet(uintptr_t unit, const char* why) {
    g_puppet = 0;
    g_puppetPhase = 0;
    g_pairPuppet = false;
    g_thrownLethal = false;  // its death was requested here, not ReleaseThrown's Majini one
    LOG("wesker moves: %s %08X out of Jill's throw (%s)", g_puppetClass.load()->name, static_cast<unsigned>(unit), why);
}

// Its death (asked by its AI or ours) plays Jill's lying motion; the SetMotion hook ends the throw once it is set.
void DieLying(uintptr_t unit, const char* why) {
    g_thrownLethal = false;
    const DWORD now = GetTickCount();
    g_puppetSince = now ? now : 1;
    g_puppetMotion = kPuppetMotions[1];
    g_puppetPhase = 4;
    LOG("wesker moves: %s %08X dies lying (%s)", g_puppetClass.load()->name, static_cast<unsigned>(unit), why);
}

bool DrivenPhaseDone(uintptr_t e, float margin);  // below
bool DrivenGetupOver(uintptr_t e, float margin);  // below

// The Executioner's (or the chainsaw Majini's) requests while it plays Jill's throw (game thread; ours pass): refused while the phase's motion
// plays, once it ended the next phase's Dmg in place of what was asked (its AI asks as soon as Dmg ends). A death asked
// meanwhile (a shot) plays lying; after the getup, or 5 s into a phase whose motion never came, its own again.
bool PuppetRequest(uintptr_t enemy, int* action) {
    if (!enemy || enemy != g_puppet.load() || g_puppetOwn.load()) return true;
    const int phase = g_puppetPhase.load();
    if (phase == 4) return true;
    const PuppetClass& puppetClass = *g_puppetClass.load();
    if (puppetClass.driven) {
        // TickDrivenPuppet moves it on; once its getup is over its AI's next action goes through (it asks once), or
        // the action planned after a forced getup in its place.
        if (phase != 3 || !DrivenGetupOver(enemy, 3.0f)) return false;
        const int then = g_puppetThen.exchange(-1);
        EndPuppet(enemy, then >= 0 ? "up again, its planned action" : "up again, its AI's next action");
        if (then >= 0) {
            LOG("wesker moves: %08X asked %X, %X in its place", static_cast<unsigned>(enemy), *action, then);
            *action = then;
            WatchKneel(enemy, then);
        }
        return true;
    }
    if (*action >= puppetClass.deathFirst && *action <= puppetClass.deathLast) {
        DieLying(enemy, "died");
        return true;
    }
    // A side ending standing (Mendez's): TickThrown ends it at its last frame (its Wait), its AI refused until then (not its getup).
    if (phase == 1 && enemy == g_standingPair.load()) return false;
    uint32_t motion = 0;
    uint8_t flags = 0;
    float frame = 0, length = 0;
    mem::Read(enemy + 0x384, motion);
    mem::Read(enemy + 0x388, flags);
    mem::Read(enemy + 0x398, frame);
    mem::Read(enemy + 0x39C, length);
    const bool done = (flags & 4) || (length > 0 && frame >= length - 1.0f);
    if (phase >= 2 && phase <= 3 && (motion & 0xFFFF) == kPuppetMotions[phase - 2] && done) {
        // The previous phase's motion still there: our Dmg was refused, asked again in this request's place.
        g_puppetMotion = kPuppetMotions[phase - 1];
        *action = puppetClass.dmg[phase - 1];
        return true;
    }
    const bool ours = phase >= 1 && phase <= 3 && (motion & 0xFFFF) == kPuppetMotions[phase - 1];
    const bool ended = ours && done;
    // 5 s for a phase whose motion never came; 15 s while its motion plays (user, 2026-11-10: "the Executioner teleports standing after the
    // knife counter" - its side, CoC 5A, is 367 frames: cut at 5 s as "phase too long", its AI back before the getup). Never once the
    // phase ended (then "it still teleports": the side ended at 5.8 s - Mercenaries plays enemies a little faster - and its end was
    // taken as too long).
    const bool late = !ended && static_cast<int32_t>(GetTickCount() - g_puppetSince.load()) > (ours ? 15000 : 5000);
    if (!ended && !late) return false;
    if (phase >= 3 || late) {
        EndPuppet(enemy, late ? "phase too long" : "up again");
        return true;
    }
    if (phase == 1 && g_thrownLethal) {
        mem::Write<int16_t>(enemy + 0x1364, 0);
        *action = puppetClass.die;
        DieLying(enemy, "killed lying");
        return true;
    }
    const DWORD now = GetTickCount();
    g_puppetSince = now ? now : 1;
    const int next = phase == 1 && g_pairPuppet.load() ? 2 : phase;  // an RE4 pair's side lies already: its getup
    // A pair's side ending on its belly (user, 2026-11-10: "after the RE6 knife counter the Executioner falls on its belly and has no getup
    // from the belly: give it the Majini's, as the one from the back after Jill's throw"): the Majini's RiseFaceDown twin em10_g05 0x55
    // instead of RiseFaceUp's 0x54, by how the body lies now (PairLyingRealign puts it under the body).
    if (next == 2 && g_pairPuppet.load() && !puppetClass.ownGetup && ((kPuppetMotions[2] >> 8) & 0xFF) == static_cast<uint32_t>(kMajiniRiseBank)) {
        const bool belly = LyingFaceDown(enemy);
        kPuppetMotions[2] = (static_cast<uint32_t>(kMajiniRiseBank) << 8) | (belly ? 0x55u : 0x54u);
        LOG("wesker moves: %s %08X gets up from its %s (a Majini's em10_g05 %X)", puppetClass.name, static_cast<unsigned>(enemy),
            belly ? "belly" : "back", belly ? 0x55 : 0x54);
    }
    g_puppetMotion = kPuppetMotions[next];
    g_puppetPhase = next + 1;
    LOG("wesker moves: %s %08X phase %d (asked %X, Dmg %X)", puppetClass.name, static_cast<unsigned>(enemy), next + 1,
        *action, puppetClass.dmg[next]);
    *action = puppetClass.dmg[next];
    return true;
}

// A driven puppet (Wesker): its thrown motion to its last frame, then its getup at once, then its AI; 8 s at most. Its
// AI asked once when its Dmg ended (refused then) and never again (user, 2026-10-25: "frozen once standing, until I shoot
// him"): his Wait 0x00 (cEm80ActWait) at the end gives it back. (The thrown motion lasting 1.26 s, not 2.43 s: "Vitesse du
// corps à corps" x1.93 speeds up the enemy of a synchronised move too, user.)
// The phase's motion at its end (within `margin` frames, or its end flag for the getup's AI request).
bool DrivenPhaseDone(uintptr_t e, float margin) {
    const int phase = g_puppetPhase.load();
    uint32_t motion = 0;
    uint16_t flags = 0;
    float frame = 0, length = 0;
    if (phase < 1 || phase > 3 || !mem::Read(e + 0x384, motion) || (motion & 0xFFFF) != kPuppetMotions[phase - 1]) return false;
    mem::Read(e + 0x388, flags);
    mem::Read(e + 0x398, frame);
    mem::Read(e + 0x39C, length);
    return (length > 0 && frame >= length - margin) || (margin > 1.0f && (flags & 4));
}

// Its getup over: at its end, or another motion in its place after 1 s (logged 2026-10-25, a forced getup: its end was
// never seen, the 8 s limit ended it, then the Wait; he fled 17 s after his fall, user: "he left").
bool DrivenGetupOver(uintptr_t e, float margin) {
    if (g_puppetPhase.load() != 3) return false;
    if (DrivenPhaseDone(e, margin)) return true;
    uint32_t motion = 0;
    return mem::Read(e + 0x384, motion) && (motion & 0xFFFF) != kPuppetMotions[2] &&
           static_cast<int32_t>(GetTickCount() - g_puppetSince.load()) > 1000;
}

void ResumeDrivenPuppet(uintptr_t e, const char* why) {
    const int then = g_puppetThen.exchange(-1);
    EndPuppet(e, why);
    if (then >= 0) {
        const bool accepted = RequestEnemy(e, static_cast<uint32_t>(then));
        if (accepted) WatchKneel(e, then);
        LOG("wesker moves: %08X its planned action %X %s", static_cast<unsigned>(e), then, accepted ? "accepted" : "refused");
        if (accepted) return;
    }
    LOG("wesker moves: %08X back to its AI (Wait %s)", static_cast<unsigned>(e), RequestEnemy(e, 0x00) ? "accepted" : "refused");
}

// The final Wesker kneeling after a neck break (Hiza 0x67): once its init ran (his kneeling motion em80 0x72 set) its
// loops count (the action object +0xD0) raised to kKneelLoops; 3 s at most.
void TickKneel() {
    const uintptr_t e = g_kneeling.load();
    if (!e) return;
    if (static_cast<int32_t>(GetTickCount() - g_kneelingTick.load()) > 3000) {
        g_kneeling = 0;
        LOG("wesker moves: %08X never knelt", static_cast<unsigned>(e));
        return;
    }
    uint32_t action = 0, motion = 0, count = 0;
    uintptr_t table = 0, hiza = 0;
    if (!mem::Read(e + 0x10E0, action) || action != 0x67 || !mem::Read(e + 0x384, motion) || (motion & 0xFFFF) != 0x72 ||
        !mem::Read(e + 0x10D0, count) || count <= 0x67 || !mem::Read(e + 0x10DC, table) || !table ||
        !mem::Read(table + 4 * 0x67, hiza) || !hiza)
        return;
    g_kneeling = 0;
    int32_t loops = 0;
    mem::Read(hiza + 0xD0, loops);
    if (loops < kKneelLoops) mem::Write<int32_t>(hiza + 0xD0, kKneelLoops);
    LOG("wesker moves: %08X on his knees for the injection, %d loops (was %d)", static_cast<unsigned>(e),
        loops < kKneelLoops ? kKneelLoops : loops, loops);
}

void TickDrivenPuppet() {
    const uintptr_t e = g_puppet.load();
    const PuppetClass& puppetClass = *g_puppetClass.load();
    const int phase = g_puppetPhase.load();
    if (!e || !puppetClass.driven || phase < 1 || phase > 3) return;
    static DWORD upSince = 0;  // its getup over, its AI's request awaited
    if (static_cast<int32_t>(GetTickCount() - g_puppetSince.load()) > 8000) {
        ResumeDrivenPuppet(e, "phase too long");
        return;
    }
    if (phase == 3 ? !DrivenGetupOver(e, 1.0f) : !DrivenPhaseDone(e, 1.0f)) {
        upSince = 0;
        return;
    }
    if (phase == 3) {
        // Its AI asks at the end of the getup (PuppetRequest ends the throw then); its Wait if it did not within 300 ms
        // (user, 2026-10-25: the Wait alone kept him idle 3 s, unable to dodge).
        if (!upSince) upSince = GetTickCount() | 1;
        if (static_cast<int32_t>(GetTickCount() - upSince) >= 300) {
            upSince = 0;
            ResumeDrivenPuppet(e, "up again, no request of its AI");
        }
        return;
    }
    const DWORD now = GetTickCount();
    g_puppetSince = now ? now : 1;
    g_puppetMotion = kPuppetMotions[2];
    g_puppetPhase = 3;
    g_puppetOwn = true;
    const bool accepted = RequestEnemy(e, puppetClass.dmg[1]);
    g_puppetOwn = false;
    LOG("wesker moves: %s %08X getup %X (Dmg %X %s)", puppetClass.name, static_cast<unsigned>(e), kPuppetMotions[2],
        puppetClass.dmg[1], accepted ? "accepted" : "refused");
    if (!accepted) {
        g_puppetMotion = 0;
        ResumeDrivenPuppet(e, "refused its getup");
    }
}

// The Majini of Jill's throw: its motion at player 1's speed while thrown (it ran x1.2 and landed at his frame 117 of
// 146), then its collision and speed back once it left BackHoldDmg 0x9C (or is gone).
int PlayerActionNamed(uintptr_t p, const char* name);  // below

// An RE4 pair's side held on player 1 every frame (user, 2026-10-31: "the victim moves much more easily and gets out of
// step with the ground's shape, never with the native neck break"): each unit followed its own root travel (bone 255's
// track: HUNK walks 2.5 m round the Ganado, the Ganado 56 cm, then falls back 75 cm; no root rotation) on its own floor
// height. Now the victim's origin is player 1's less his travel so far plus its own (both from the pair's start, its
// yaw kept), at his height; once his move is over, from where his travel left him. Also its corpse's fall.
// A pair's sides from their source: an RE4 pair (DataDir\motions, re6_motions.cpp) or Josh's own list (kJoshPairVictim).
uint32_t PairSideMotion(uintptr_t enemy, int victim) {
    if (victim >= kRe6PairVictim)
        return EnemyMotionSlot(enemy, Re6MeleeEntry(static_cast<uint16_t>(victim - kRe6PairVictim)), "re6_melee.lmt");
    return victim >= kJoshPairVictim ? EnemyMotionSlot(enemy, JoshMotionEntry(static_cast<uint16_t>(victim - kJoshPairVictim)),
                                                      "pl04action (Josh)")
                                     : PairVictimMotion(enemy, static_cast<uint16_t>(victim));
}

// A left-handed player 1 (user, 2026-11-10: "your offsets are not valid left-handed: the knife counter, perfect, puts Chris a good 30 cm
// to the enemy's left"): the game plays his motions mirrored (a left-handed player's requests toggle the layer's mirror bit 0x100 but for
// five of bank 1's, swaps.cpp MirroredForLeftHand), so the whole pair is played as its mirror image: the victim's side mirrored too (its
// layer 0's bit, a Majini: TickPairLock), the pair's places and both sides' root travels with their x negated, their turns negated. Set
// at each pair's start from player 1's hand (P+0x1AF9 = 1: left).
std::atomic<bool> g_pairMirror{ false };
// The pair mirrored otherwise than player 1's hand mirrors his motions (RE6's special counters on a Majini holding its weapon in its left
// hand, user 2026-11-10: "it attacks with its left hand and Chris counters with his right"): his layer 0's mirror bit set to the pair's
// every frame of the move (the move tick), the victim's too (TickPairLock).
std::atomic<bool> g_flipPlayerMirror{ false };

bool PairRootAt(int victim, float frame, float (&out)[3]) {
    const bool ok = victim >= kRe6PairVictim ? MotionRootAt(Re6MeleeEntry(static_cast<uint16_t>(victim - kRe6PairVictim)), frame, out)
                    : victim >= kJoshPairVictim
                        ? MotionRootAt(JoshMotionEntry(static_cast<uint16_t>(victim - kJoshPairVictim)), frame, out)
                        : ForeignRootAt(3, static_cast<uint16_t>(victim), frame, out);
    if (ok && g_pairMirror.load(std::memory_order_relaxed)) out[0] = -out[0];
    return ok;
}

// The victim side's root turn at `frame` (radians; 0 without a rotation track).
float PairRootYawAt(int victim, float frame) {
    float yaw = 0.0f;
    if (victim >= kRe6PairVictim) MotionRootYawAt(Re6MeleeEntry(static_cast<uint16_t>(victim - kRe6PairVictim)), frame, yaw);
    else if (victim >= kJoshPairVictim) MotionRootYawAt(JoshMotionEntry(static_cast<uint16_t>(victim - kJoshPairVictim)), frame, yaw);
    else ForeignRootYawAt(3, static_cast<uint16_t>(victim), frame, yaw);
    return g_pairMirror.load(std::memory_order_relaxed) ? -yaw : yaw;
}

bool PlayerSideRootAt(int bank, uint16_t index, float frame, float (&out)[3]) {
    const bool ok = bank == kRe6MeleeBank   ? index != 0xFFFF && MotionRootAt(Re6MeleeEntry(index), frame, out)
                    : bank == kJoshActBank ? MotionRootAt(JoshMotionEntry(index), frame, out)
                                           : ForeignRootAt(bank == kRe6EvadeBank ? 4 : bank == kRe3DodgeBank ? 5 : bank == kRe9Bank ? 6 : bank - kRe4LeonBank,
                                                           index, frame, out);
    if (ok && g_pairMirror.load(std::memory_order_relaxed)) out[0] = -out[0];  // his motion mirrored by the game (a pair's only)
    return ok;
}

struct PairLock {
    uintptr_t unit = 0;
    int chrisBank = 0;  // player 1's move: its bank (PlayerSideRootAt)
    uint16_t chrisIndex = 0, victimIndex = 0;
    uint32_t chrisMotion = 0;
    float victimYaw = 0.0f;  // the pair's yaw
    float chrisYaw = 0.0f;   // player 1's (turned by his test slider)
    float offset[2]{};       // the victim's origin from player 1's at the start (his test sliders' move)
    float anchor[3]{};       // player 1's origin less his travel, the last time his move played
    bool chrisDone = false;
    bool logged = false;
    float start[3]{};  // player 1's origin at the start
    // The walls (user, 2026-11-10: "thrown towards an obstacle the body goes less far because of the collision, and the particles are
    // behind the wall as if it had gone through"): the game moves the victim by its root and stops it at a wall, the lock wrote it on
    // through. Between two writes the game should move it by its travel's step; what it moved less (a wall) is kept as `shift`. Only
    // once the game is seen moving it by its root (moved / planned over its first 20 cm), so a victim the game does not move is not
    // held in place.
    float shift[2]{};
    float lastPlace[3]{};
    float lastTravel[2]{};
    bool written = false;
    float moved = 0.0f, planned = 0.0f;
    int gameMoves = -1;  // -1 not known yet, 0 no, 1 yes
    bool takesOff = false;  // Re6PairTakesOff: blown off once its root leaves the floor
    bool mirrored = false;       // its victim's layer 0 mirrored by the trainer (g_pairMirror, a Majini)
    bool mirrorChecked = false;  // looked at once
    // An environmental execution (AlignPlayerToObstacle): both units slid into the pair's places over its first kEnvSlideFrames frames
    // from where they stood (user, 2026-11-11: "make the place against the wall more generous than RE6's"): player 1's offset still to
    // go (slideP, applied so far appliedP) and the victim's (slideV, from its own frame). No wall following then (the obstacle is the
    // pair's own).
    bool env = false;
    float slideP[2]{}, appliedP[2]{}, slideV[2]{};
    // Its frames (user, 2026-11-16: the executions given priority over the weapon steal with a wider tolerance): 6 cm a frame at most, 14
    // to 30 frames.
    float slideFrames = 14.0f;
    // From a height: the victim's height off the pair's (its side made for a 100 cm ledge: from below `victimDy` = the ledge's height - 100,
    // let go over its frames decayFrom-decayTo as it comes down; from above -the height, the pair's floor under player 1's); player 1
    // driven from above (his root's drop scaled to the ledge's height, dropScale; his root's height at the start rootY0).
    float victimDy = 0.0f, decayFrom = 0.0f, decayTo = 0.0f;
    bool drivePlayer = false;
    float dropScale = 1.0f, rootY0 = 0.0f;
    // The push over a barrier into the void (Re6PairFallsOff): the edge's plane (n . (x, z) + d = 0, n towards player 1's side); its victim
    // handed to the game's blow-off once 15 cm past it or its root going down.
    bool fallsOff = false;
    float edgeN[2]{}, edgeD = 0.0f;
    uint32_t altMotion = 0;  // the side it played before SetPairLockVictim (until the death's motion replaces it)
    // RE9's wall executions (research, user 2026-11-17: "the enemies still go through the walls"): its wall's plane (edgeN / edgeD) and the
    // victim's joints' nearest approach to it so far (cm, negative: through it).
    bool re9Wall = false;   // also: player 1 held on the pair's place (his root travel), never pushed off it
    float re9Nearest = 1e9f;
    DWORD re9Told = 0;
    // RE9's gun finishers (user, 2026-11-17: "Chris is not always well placed against the zombie, sometimes right, sometimes off"): player 1
    // held on the pair's place and on its way, as the victim's side is (its yaw fixed at the start: a turn of his - the mouse through RE6's
    // locomotion in the carrier action, the RE6 quick shot's aim - took him off it).
    bool held = false;
    float heldYaw = 0.0f;
    // Research (user, 2026-11-19: "the finishers still shift sometimes, even with nobody and no wall around"): the collision put back by
    // the game told once a pair, the offsets of both units from where the lock wants them (after the game's update) told now and then.
    bool collisionTold = false;
    bool mirrorTold = false;
    DWORD offTold = 0;
    // The victim's hips against player 1 (both as the game's last update left them): a jump between two frames logged (what the eye sees).
    float rel[2]{};
    bool relKnown = false;
    DWORD relTold = 0;
};
constexpr float kEnvSlideFrames = 14.0f;

// A unit put at `place` with its terrain collision's last place moved as much (user, 2026-11-11: "from above Chris does not come down from
// the ledge, he stays caught on the invisible wall: free him as in a jump down"; "from below the enemy went up then came back down on to
// the ledge"): the collision moves a unit from its last place (+0x1170, +0x11D0: player.cpp "Rester sur place en réactivant les
// collisions"; the Majini have them at the same offsets, read 2026-11-11, research/env_collision_fields.py) to its place, stopped by
// the walls in between.
void PlaceUnit(uintptr_t unit, const float (&place)[3]) {
    float at[3]{};
    if (!unit || !mem::SafeRead(reinterpret_cast<void*>(unit + 0x30), at, sizeof(at))) return;
    for (uintptr_t field : { 0x1170u, 0x11D0u }) {
        float last[3]{};
        if (!mem::SafeRead(reinterpret_cast<void*>(unit + field), last, sizeof(last))) continue;
        for (int i = 0; i < 3; ++i) last[i] += place[i] - at[i];
        mem::SafeWrite(reinterpret_cast<void*>(unit + field), last, sizeof(last));
    }
    mem::SafeWrite(reinterpret_cast<void*>(unit + 0x30), place, sizeof(place));
}
void MoveWithCollision(uintptr_t unit, const float (&place)[3]) { PlaceUnit(unit, place); }
PairLock g_pairLock;  // render thread

// The mirror bit the trainer set taken back from the pair's victim (alive, still on the pair's motion) when its side is cut: a motion
// the game sets next has its own mode.
void UnmirrorPairVictim() {
    PairLock& lock = g_pairLock;
    if (!lock.mirrored || !lock.unit) return;
    lock.mirrored = false;
    bool alive = false;
    for (uintptr_t u : actors::Enemies()) alive = alive || u == lock.unit;
    uint32_t motion = 0;
    uint16_t mode = 0;
    if (alive && mem::Read(lock.unit + 0x384, motion) && (motion & 0xFFFF) == (g_pairMotion.load() & 0xFFFF) &&
        mem::Read(lock.unit + 0x38A, mode) && (mode & 0x100))
        mem::Write<uint16_t>(lock.unit + 0x38A, static_cast<uint16_t>(mode & ~0x100));
}

void StartPairLock(uintptr_t victim, uintptr_t p, const CombatMove& move, const float* origin, float yaw, float chrisYaw) {
    g_pairLock = {};
    float pos[3]{};
    if (!mem::SafeRead(reinterpret_cast<void*>(p + 0x30), pos, sizeof(pos))) return;
    g_pairLock.unit = victim;
    g_pairLock.chrisBank = move.bank;
    g_pairLock.chrisIndex = move.index;
    g_pairLock.victimIndex = static_cast<uint16_t>(move.victim);
    g_pairLock.chrisMotion = MoveMotion(move.bank, move.index);
    g_pairLock.victimYaw = yaw;
    g_pairLock.chrisYaw = chrisYaw;
    g_pairLock.takesOff = move.victim >= kRe6PairVictim && Re6PairTakesOff(move.id);
    g_pairLock.offset[0] = origin[0] - pos[0];
    g_pairLock.offset[1] = origin[2] - pos[2];
    std::memcpy(g_pairLock.anchor, pos, sizeof(pos));
    std::memcpy(g_pairLock.start, pos, sizeof(pos));
}

void TickLedgeKick();  // below

// KillPairVictim (RE9's wall kicks): the lock follows another side of the pair from now on (its root travel), the one played until now
// accepted until the death's motion replaces it.
std::atomic<uint32_t> g_pairMotionAlt{ 0 };
void SetPairLockVictim(uintptr_t enemy, int victim) {
    if (g_pairLock.unit != enemy) return;
    g_pairLock.altMotion = g_pairLock.altMotion ? g_pairLock.altMotion : static_cast<uint32_t>(PairSideMotion(enemy, g_pairLock.victimIndex));
    g_pairLock.victimIndex = static_cast<uint16_t>(victim);
    g_pairMotionAlt = g_pairLock.altMotion;
}

// The push over a barrier into the void (Re6PairFallsOff): once its victim is 15 cm past the edge or its root goes down, the pair lets it go -
// put 45 cm past the edge's plane (its collision clear of the barrier's invisible wall) at the top's height, dead (the fall kills: RE6's J'avo
// falls 15 m) and blown off away from the edge by the game, whose gravity takes it down to the real floor below and ends it there ("dead
// when it lands", as a lethal shotgun blow-off). Facing player 1 (4C) the straight flight backwards (0x52A); its back to him (4A) the game's
// own blow-off from behind.
bool FallOffLedge(PairLock& lock, float rootY, float frame) {
    float at[3]{}, q[4]{};
    if (!mem::SafeRead(reinterpret_cast<void*>(lock.unit + 0x30), at, sizeof(at)) || !mem::SafeRead(reinterpret_cast<void*>(lock.unit + 0x40), q, sizeof(q)))
        return false;
    const float past = -(lock.edgeN[0] * at[0] + lock.edgeN[1] * at[2] + lock.edgeD);
    if (rootY > -10.0f && past < 15.0f) return false;
    const uintptr_t e = lock.unit;
    UnmirrorPairVictim();
    lock.unit = 0;
    g_pairVictim = 0;
    const bool counted = g_thrownLethal;  // its blow killed it already (NoteTrainerMeleeKill done)
    g_thrownLethal = false;  // ReleaseThrown would kill it lying
    if (e == g_thrownUnit.load()) ReleaseThrown(true);
    if (!counted) NoteTrainerMeleeKill(e);
    mem::Write<int16_t>(e + 0x1364, 0);
    constexpr float kClear = 45.0f;
    float place[3] = { at[0], lock.anchor[1], at[2] };
    // Not when it is far on player 1's side of the edge (user, 2026-11-18: "sometimes the enemy is not placed right, it goes the opposite
    // way" - logged: let go 335 cm from the edge, put 380 cm on past it): a wrong edge, blown off from where it is.
    if (past < kClear && past > -60.0f) {
        place[0] -= lock.edgeN[0] * (kClear - past);
        place[2] -= lock.edgeN[1] * (kClear - past);
    }
    PlaceUnit(e, place);
    const float yaw = 2.0f * std::atan2(q[1], q[3]);
    const bool facingPlayer = std::sin(yaw) * lock.edgeN[0] + std::cos(yaw) * lock.edgeN[1] > 0.0f;
    if (facingPlayer) {
        const DWORD now = GetTickCount();
        g_straightBlowTick = now ? now : 1;
        g_straightBlowUnit = e;  // its flight 0x52A, its landing 0x52B (WeskerMoveMotion)
    }
    const float from[3] = { place[0] + lock.edgeN[0] * 100.0f, place[1], place[2] + lock.edgeN[1] * 100.0f };
    const bool asked = MajiniBlowOffFrom(e, from, 1);
    LOG("wesker moves: %08X pushed over the barrier at its frame %.0f (%.0f cm past the edge, its root %.0f cm): blown off %s, dead when it lands, %s",
        static_cast<unsigned>(e), frame, past, rootY, facingPlayer ? "backwards" : "from behind", asked ? "asked" : "refused");
    return true;
}

void TickPairLock() {
    PairLock& lock = g_pairLock;
    if (const uintptr_t drop = g_pairLockDrop.exchange(0); drop && drop == lock.unit) lock.unit = 0;  // let go (SettlePinned)
    if (!lock.unit) return;
    const uintptr_t p = actors::InGame() ? actors::Player(0) : 0;
    bool alive = false;
    for (uintptr_t u : actors::Enemies()) alive = alive || u == lock.unit;
    uint32_t motion = 0;
    float frame = 0.0f, length = 0.0f;
    if (!p || !alive || !mem::Read(lock.unit + 0x384, motion) ||
        ((motion & 0xFFFF) != (g_pairMotion.load() & 0xFFFF) && (!lock.altMotion || (motion & 0xFFFF) != (lock.altMotion & 0xFFFF))) ||
        !mem::Read(lock.unit + 0x398, frame) || !mem::Read(lock.unit + 0x39C, length) || frame >= length - 0.5f) {
        UnmirrorPairVictim();
        lock.unit = 0;  // its side over: its own motions from there
        return;
    }
    // Its collision kept off while the lock holds it (CollisionOff at the pair's start; its object +0x1944, flag 0x400): a death or a hit
    // reaction asked during the pair may put it back, and the game's collision then pushes it off its place (user, 2026-11-19: "the
    // finishers still shift sometimes, with nobody and no wall around").
    {
        uintptr_t object = 0;
        uint32_t flags = 0, action = 0;
        if (mem::Read(lock.unit + 0x1944, object) && object && mem::Read(object + 4, flags) && (flags & 0x400)) {
            CollisionOff(lock.unit);
            if (!lock.collisionTold) {
                lock.collisionTold = true;
                mem::Read(lock.unit + 0x10E0, action);
                LOG("pair lock: %08X's collision back on (its action %X, frame %.0f): off again", static_cast<unsigned>(lock.unit), action, frame);
            }
        }
    }
    // The pair mirrored (a left-handed player 1): its victim's side too - layer 0's mode (+0x380 + 0xA), bit 0x100 as a left-handed
    // player's - on a Majini (its skeleton a man's). The game mirrors it itself for a left-handed attacker (user-verified 2026-11-10:
    // its mode 0146 at the pair's start, 0046 otherwise; "the left-handed mode works"): only set when it did not.
    const bool wantMirror = g_pairMirror.load(std::memory_order_relaxed);
    if ((wantMirror || g_flipPlayerMirror.load(std::memory_order_relaxed)) && !lock.mirrorChecked && IsMajiniEnemy(lock.unit)) {
        uint16_t mode = 0;
        if (mem::Read(lock.unit + 0x38A, mode)) {
            lock.mirrorChecked = true;
            if (wantMirror && !(mode & 0x100)) {
                mem::Write<uint16_t>(lock.unit + 0x38A, static_cast<uint16_t>(mode | 0x100));
                lock.mirrored = true;
            } else if (!wantMirror && (mode & 0x100)) {  // mirrored by the game for a left-handed player 1, not the pair
                mem::Write<uint16_t>(lock.unit + 0x38A, static_cast<uint16_t>(mode & ~0x100));
            }
            LOG("pair lock: %08X's side %s (its mode %04X%s)", static_cast<unsigned>(lock.unit), wantMirror ? "mirrored" : "not mirrored", mode,
                lock.mirrored ? ", set by the trainer" : "");
        }
    } else if (lock.mirrorChecked || IsMajiniEnemy(lock.unit)) {
        // Kept so every frame, whatever player 1's hand (user, 2026-11-19: "the front finisher still shifts now and then" - logged, at the
        // victim's death the game set its layer's mirror bit now and then, mode 0006 -> 0106, right-handed: its side drawn mirrored, its hips
        // 44 cm aside of its origin to -47, a 92 cm jump; left-handed it was cleared the same way): put back whenever something changed it.
        uint16_t mode = 0;
        if (mem::Read(lock.unit + 0x38A, mode) && ((mode & 0x100) != 0) != wantMirror) {
            mem::Write<uint16_t>(lock.unit + 0x38A, static_cast<uint16_t>(wantMirror ? (mode | 0x100) : (mode & ~0x100)));
            if (wantMirror) lock.mirrored = true;
            if (!lock.mirrorTold) {
                lock.mirrorTold = true;
                uint32_t action = 0;
                mem::Read(lock.unit + 0x10E0, action);
                LOG("pair lock: %08X's side %s again at its frame %.0f (its action %X, mode %04X)", static_cast<unsigned>(lock.unit),
                    wantMirror ? "mirrored" : "unmirrored", frame, action, mode);
            }
        }
    }
    auto world = [](const float (&v)[3], float yaw, float& x, float& z) {
        const float c = std::cos(yaw), s = std::sin(yaw);
        x = v[0] * c + v[2] * s;
        z = -v[0] * s + v[2] * c;
    };
    {
        float hips[3]{}, me[3]{};
        if (HipsWorld(lock.unit, hips) && mem::SafeRead(reinterpret_cast<void*>(p + 0x30), me, sizeof(me))) {
            const float rel[2] = { hips[0] - me[0], hips[2] - me[2] };
            const float jump = std::hypot(rel[0] - lock.rel[0], rel[1] - lock.rel[1]);
            if (lock.relKnown && jump > 8.0f && GetTickCount() - lock.relTold > 100) {
                lock.relTold = GetTickCount();
                uint32_t action = 0;
                mem::Read(lock.unit + 0x10E0, action);
                LOG("pair lock: the victim's hips moved %.0f cm against player 1 in a frame (its frame %.0f, action %X): now %.0f / %.0f from him",
                    jump, frame, action, rel[0], rel[1]);
            }
            std::memcpy(lock.rel, rel, sizeof(rel));
            lock.relKnown = true;
            // Research (user, 2026-11-19: "the front finisher still shifts", right-handed too: its hips jump 87-95 cm at its death, its unit
            // and yaw unchanged): every ~8 frames of the pair, both units and both hips (each from its own unit), to tell which drawing is right.
            static uintptr_t researchUnit = 0;
            static int researchLines = 0;
            static float researchFrame = -100.0f;
            if (researchUnit != lock.unit || frame < researchFrame) researchUnit = lock.unit, researchLines = 0, researchFrame = -100.0f;
            float at[3]{}, q[4]{}, myHips[3]{};
            uint32_t action = 0;
            uint16_t mode = 0;
            if (researchLines < 30 && frame - researchFrame >= 8.0f && mem::SafeRead(reinterpret_cast<void*>(lock.unit + 0x30), at, sizeof(at)) &&
                mem::SafeRead(reinterpret_cast<void*>(lock.unit + 0x40), q, sizeof(q)) && mem::Read(lock.unit + 0x10E0, action) &&
                mem::Read(lock.unit + 0x38A, mode) && HipsWorld(p, myHips)) {
                ++researchLines;
                researchFrame = frame;
                LOG("pair research: frame %.0f action %X mode %04X: its unit %.0f / %.0f from his, its hips %.0f / %.0f from its unit, his hips %.0f / %.0f "
                    "from his unit (yaw %.0f)",
                    frame, action, mode, at[0] - me[0], at[2] - me[2], hips[0] - at[0], hips[2] - at[2], myHips[0] - me[0], myHips[2] - me[2],
                    2.0f * std::atan2(q[1], q[3]) * 57.2958f);
            }
        }
    }
    uint32_t chrisMotion = 0;
    float chrisFrame = 0.0f, pos[3]{};
    if (!lock.chrisDone && mem::Read(p + 0x384, chrisMotion) && (chrisMotion & 0xFFFF) == (lock.chrisMotion & 0xFFFF) &&
        mem::Read(p + 0x398, chrisFrame) && mem::SafeRead(reinterpret_cast<void*>(p + 0x30), pos, sizeof(pos))) {
        if (lock.env) {  // his slide to the pair's place (he started where he stood)
            const float k = 1.0f - std::clamp(chrisFrame / lock.slideFrames, 0.0f, 1.0f);
            const float want[2] = { lock.slideP[0] * k, lock.slideP[1] * k };
            if (want[0] != lock.appliedP[0] || want[1] != lock.appliedP[1]) {
                pos[0] += want[0] - lock.appliedP[0];
                pos[2] += want[1] - lock.appliedP[1];
                if (!lock.re9Wall) PlaceUnit(p, pos);  // RE9's: held below
                lock.appliedP[0] = want[0];
                lock.appliedP[1] = want[1];
            }
        }
        float root[3]{}, x = 0.0f, z = 0.0f;
        if (PlayerSideRootAt(lock.chrisBank, lock.chrisIndex, chrisFrame, root)) world(root, lock.chrisYaw, x, z);
        float anchorFrom[2] = { 0.0f, 0.0f };  // where player 1 is taken to be for the victim's place: his written place, or where a wall held him
        bool blocked = false;
        if (lock.drivePlayer) {  // from above: his place written from the pair's (the ledge's edge and its invisible walls not in the way)
            pos[0] = lock.start[0] + x + lock.appliedP[0];
            pos[1] = lock.start[1] + (root[1] - lock.rootY0) * lock.dropScale;
            pos[2] = lock.start[2] + z + lock.appliedP[1];
            PlaceUnit(p, pos);
        } else if (lock.re9Wall || lock.held) {  // RE9's wall: his place the pair's (the other enemies' pushes undone every frame)
            // A plain write (user, 2026-11-17: "Chris went through the walls and the floor" - PlaceUnit moved his collision's last place
            // with him, nothing stopped him): the game's collision takes him from his last place to it, stopped by the walls.
            const float found[2] = { pos[0], pos[2] };
            pos[0] = lock.start[0] + x + lock.appliedP[0];
            pos[2] = lock.start[2] + z + lock.appliedP[1];
            const float off = std::hypot(found[0] - pos[0], found[1] - pos[2]);
            if (off > 3.0f && chrisFrame > 1.0f && GetTickCount() - lock.offTold > 250) {
                lock.offTold = GetTickCount();
                uint32_t action = 0;
                mem::Read(p + 0x10E0, action);
                LOG("pair lock: player 1 found %.0f cm off his place (%.0f / %.0f) at his frame %.0f (action %X)%s", off, found[0] - pos[0],
                    found[1] - pos[2], chrisFrame, action, lock.held ? ": the victim follows him" : "");
            }
            // Held short of his place (user, 2026-11-19: "the front knife finisher against a wall: the enemy still shifts" - logged, player 1
            // stopped 7-22 cm back from his place for 50 frames, the victim on its own place): the victim's side played from where he is, so
            // the two stay together. Written to his place all the same (another enemy's push undone).
            if (lock.held && off > 3.0f && chrisFrame > 1.0f) {
                anchorFrom[0] = found[0];
                anchorFrom[1] = found[1];
                blocked = true;
            }
            mem::SafeWrite(reinterpret_cast<void*>(p + 0x30), pos, sizeof(pos));
            if (lock.held) {  // the gun finishers: his way too (his body's quaternion and facing; the camera's aim yaw left free)
                const float quat[4] = { 0.0f, std::sin(lock.heldYaw * 0.5f), 0.0f, std::cos(lock.heldYaw * 0.5f) };
                mem::SafeWrite(reinterpret_cast<void*>(p + 0x40), quat, sizeof(quat));
                mem::Write(p + 0x1024, lock.heldYaw);
            }
        }
        if (!lock.logged && chrisFrame >= 60.0f) {  // the units do follow their root travel (checked once a pair)
            lock.logged = true;
            LOG("wesker moves: pair at frame %.0f: player 1 moved %.0f cm from the start for a root travel of %.0f cm",
                chrisFrame, std::hypot(pos[0] - lock.start[0], pos[2] - lock.start[2]), std::hypot(x, z));
            // Research (user, 2026-11-12: "sometimes during the weapon counters the Majini's legs go strange"): its eight motion layers
            // (motion, weight +0x14, frame +0x18) at that frame.
            char layers[320]{};
            int used = 0;
            for (int layer = 0; layer < 8 && used >= 0 && used < static_cast<int>(sizeof(layers)); ++layer) {
                const uintptr_t record = lock.unit + 0x380 + 0xE0 * layer;
                uint32_t motion = 0;
                float weight = 0.0f, frame = 0.0f;
                mem::Read(record + 4, motion);
                mem::Read(record + 0x14, weight);
                mem::Read(record + 0x18, frame);
                const int n = sprintf_s(layers + used, sizeof(layers) - used, " %d:%X w%.2f f%.0f", layer, motion & 0xFFFF, weight, frame);
                used = n > 0 ? used + n : -1;
            }
            LOG("pair research: the victim %08X's layers%s", static_cast<unsigned>(lock.unit), layers);
        }
        lock.anchor[0] = (blocked ? anchorFrom[0] : pos[0]) - x - lock.appliedP[0];
        lock.anchor[1] = lock.drivePlayer ? lock.start[1] : pos[1];
        lock.anchor[2] = (blocked ? anchorFrom[1] : pos[2]) - z - lock.appliedP[1];
    } else {
        lock.chrisDone = true;
    }
    float root[3]{}, x = 0.0f, z = 0.0f;
    if (!PairRootAt(lock.victimIndex, frame, root)) return;
    world(root, lock.victimYaw, x, z);
    if (lock.fallsOff && IsMajiniEnemy(lock.unit) && FallOffLedge(lock, root[1], frame)) return;
    if (lock.takesOff && root[1] > 60.0f && IsMajiniEnemy(lock.unit)) {
        // Let go by Jake and flying (user: "wait until Jake lets it go and it flies"; its root 60 cm up: frame 114, 148 for the belly one, its
        // hips 97 cm up), put down on player 1's floor (the blow-off starts with its hips about 100 cm up): the pair over, the Majini blown off
        // along the throw's way (its root's travel over the next frames), facing
        // back against it (a front hit: the straight blow-off backwards), dead when it lands if the blow was lethal (TickThrown kept it at 1).
        const uintptr_t e = lock.unit;
        float ahead[3]{}, ax = 0.0f, az = 0.0f, pos[3]{};
        PairRootAt(lock.victimIndex, frame + 8.0f, ahead);
        world(ahead, lock.victimYaw, ax, az);
        float dx = ax - x, dz = az - z;
        float len = std::hypot(dx, dz);
        const float facing = lock.victimYaw + PairRootYawAt(lock.victimIndex, frame);
        if (len < 1.0f) {  // no travel yet: backwards from its facing
            dx = -std::sin(facing), dz = -std::cos(facing), len = 1.0f;
        }
        dx /= len, dz /= len;
        UnmirrorPairVictim();
        lock.unit = 0;
        g_pairVictim = 0;
        const bool lethal = g_thrownLethal;
        g_thrownLethal = false;  // ReleaseThrown would kill it lying
        if (e == g_thrownUnit.load()) ReleaseThrown(true);
        if (lethal) mem::Write<int16_t>(e + 0x1364, 0);
        const float back = std::atan2(-dx, -dz);
        const float quat[4] = { 0.0f, std::sin(back * 0.5f), 0.0f, std::cos(back * 0.5f) };
        mem::SafeWrite(reinterpret_cast<void*>(e + 0x40), quat, sizeof(quat));
        bool asked = false;
        if (mem::SafeRead(reinterpret_cast<void*>(e + 0x30), pos, sizeof(pos))) {
            pos[1] = lock.anchor[1];
            mem::SafeWrite(reinterpret_cast<void*>(e + 0x30), pos, sizeof(pos));
            const float from[3] = { pos[0] - dx * 100.0f, pos[1], pos[2] - dz * 100.0f };
            const DWORD now = GetTickCount();
            g_straightBlowTick = now ? now : 1;
            g_straightBlowUnit = e;  // its flight 0x52A, its landing 0x52B (WeskerMoveMotion)
            asked = MajiniBlowOffFrom(e, from, 1);
        }
        LOG("wesker moves: %08X takes off at its frame %.0f: blown off along the throw (%.2f %.2f)%s, %s", static_cast<unsigned>(e), frame, dx,
            dz, lethal ? ", dead when it lands" : "", asked ? "asked" : "refused");
        return;
    }
    float actual[3]{};
    // Not for the held pairs (the finishers: placed without the game's sweep, the walls not followed).
    if (!lock.env && !lock.held && lock.written && mem::SafeRead(reinterpret_cast<void*>(lock.unit + 0x30), actual, sizeof(actual))) {
        const float stepX = x - lock.lastTravel[0], stepZ = z - lock.lastTravel[1];
        const float step = std::hypot(stepX, stepZ), went = std::hypot(actual[0] - lock.lastPlace[0], actual[2] - lock.lastPlace[2]);
        if (lock.gameMoves < 0 && step > 0.5f && step < 50.0f) {
            lock.planned += step;
            lock.moved += std::min(went, step * 2.0f);
            if (lock.planned >= 20.0f) {
                lock.gameMoves = lock.moved >= 0.5f * lock.planned ? 1 : 0;
                LOG("pair lock: the game moved its victim %.0f cm for %.0f cm of travel: %s", lock.moved, lock.planned,
                    lock.gameMoves ? "walls followed" : "placed by the lock alone");
            }
        }
        // What it went short of the step (the directions may differ a little in turns: the distances only), taken back along the step.
        if (lock.gameMoves == 1 && step > 0.5f && step < 50.0f) {
            const float off = step - went;
            if (off > 1.5f) {
                lock.shift[0] -= stepX / step * off;
                lock.shift[1] -= stepZ / step * off;
                static ULONGLONG told = 0;
                if (GetTickCount64() - told > 500) {
                    told = GetTickCount64();
                    LOG("pair lock: its victim held %.0f cm short (a wall), %.0f cm in all", off, std::hypot(lock.shift[0], lock.shift[1]));
                }
            }
        }
    }
    // Its height: the root's when it is thrown up (user, 2026-11-10, Jake's Ground: "it never falls back to the ground and dies in the air";
    // RE6's thrown sides go up to 70-114 cm), never under player 1's floor (RE6's wall / table sides keep their root at -100 cm). RE6's sides only.
    const float slid = lock.env ? 1.0f - std::clamp(frame / lock.slideFrames, 0.0f, 1.0f) : 0.0f;  // its own slide to its place
    const float dy = lock.decayTo > lock.decayFrom
                         ? lock.victimDy * (1.0f - std::clamp((frame - lock.decayFrom) / (lock.decayTo - lock.decayFrom), 0.0f, 1.0f))
                         : lock.victimDy;
    const float place[3] = { lock.anchor[0] + lock.offset[0] + x + lock.shift[0] + lock.slideV[0] * slid,
                             lock.anchor[1] + (lock.victimIndex >= kRe6PairVictim ? std::max(0.0f, root[1]) : 0.0f) + dy,
                             lock.anchor[2] + lock.offset[1] + z + lock.shift[1] + lock.slideV[1] * slid };
    if (lock.written && !lock.env) {
        float found[3]{};
        if (mem::SafeRead(reinterpret_cast<void*>(lock.unit + 0x30), found, sizeof(found))) {
            const float off = std::hypot(found[0] - place[0], found[2] - place[2]);
            if (off > 4.0f && GetTickCount() - lock.offTold > 250) {
                lock.offTold = GetTickCount();
                uintptr_t object = 0;
                uint32_t flags = 0, action = 0;
                mem::Read(lock.unit + 0x10E0, action);
                if (mem::Read(lock.unit + 0x1944, object) && object) mem::Read(object + 4, flags);
                LOG("pair lock: its victim %08X found %.0f cm off its place (%.0f / %.0f) at its frame %.0f (action %X, collision %s, the game %s)",
                    static_cast<unsigned>(lock.unit), off, found[0] - place[0], found[2] - place[2], frame, action, (flags & 0x400) ? "on" : "off",
                    lock.gameMoves == 1 ? "moves it" : lock.gameMoves == 0 ? "does not move it" : "not known yet");
            }
        }
    }
    std::memcpy(lock.lastPlace, place, sizeof(place));
    lock.lastTravel[0] = x;
    lock.lastTravel[1] = z;
    lock.written = true;
    // Its facing turned by its root's turn (RE6's victims turn up to 180 degrees: user, 2026-11-10, "turned the wrong way at the end").
    const float facing = lock.victimYaw + PairRootYawAt(lock.victimIndex, frame);
    const float quat[4] = { 0.0f, std::sin(facing * 0.5f), 0.0f, std::cos(facing * 0.5f) };
    // Not the held pairs every frame (user, 2026-11-19: "the Majini went under the floor, only its head out" with it): their start only.
    if (lock.env) PlaceUnit(lock.unit, place);
    else mem::SafeWrite(reinterpret_cast<void*>(lock.unit + 0x30), place, sizeof(place));
    mem::SafeWrite(reinterpret_cast<void*>(lock.unit + 0x40), quat, sizeof(quat));
    // Its world yaw too (+0x1024: the game rebuilds the quaternion from it - user, 2026-11-19, "still random over many tries": logged, the
    // same finisher's corpse 25 cm aside from one try to the next at the same frame, its pose turned 7 degrees, after its death action).
    if (lock.held) mem::Write(lock.unit + 0x1024, std::atan2(quat[1], quat[3]) * 2.0f);
    // RE9's wall: its joints (20 cm over its floor at least) against the wall's plane, a new nearest approach under 6 cm logged.
    uintptr_t joints = 0;
    uint32_t count = 0;
    if (lock.re9Wall && mem::Read(lock.unit + 0x318, joints) && joints && mem::Read(lock.unit + 0x314, count)) {
        float nearest = 1e9f, at[3]{};
        uint8_t nearestId = 0;
        for (uint32_t j = 0; j < std::min<uint32_t>(count, 0x100); ++j) {
            uint8_t id = 0;
            float w[3]{};
            if (!mem::Read(joints + j * 0x90 + 7, id) || !mem::SafeRead(reinterpret_cast<void*>(joints + j * 0x90 + 0x80), w, sizeof(w)) ||
                w[1] < lock.anchor[1] + 20.0f)
                continue;
            const float d = lock.edgeN[0] * w[0] + lock.edgeN[1] * w[2] + lock.edgeD;
            if (d < nearest) {
                nearest = d;
                nearestId = id;
                std::memcpy(at, w, sizeof(at));
            }
        }
        if (nearest < lock.re9Nearest - 2.0f && nearest < 6.0f && GetTickCount() - lock.re9Told > 150) {
            lock.re9Told = GetTickCount();
            LOG("re9 wall research: frame %.0f, its joint %u %.0f cm %s the wall (%.0f cm up)", frame, nearestId, std::fabs(nearest),
                nearest < 0.0f ? "THROUGH" : "before", at[1] - lock.anchor[1]);
        }
        lock.re9Nearest = std::min(lock.re9Nearest, nearest);
    }
}

// RE9's pinned Majini let go at its Finisher's impact (user, 2026-11-17: "once I attack it leaves the wall and plays its native stagger:
// it must stay pinned to the wall until the impact"), from the game thread (the enemy's OnHit: the game's own Finisher, any other hit) or
// the render thread (a trainer move's hit window, TickMove): its unit under its body and turned to it (the pair's unit stood at player 1's
// place), out of the pair - the blow's reaction then plays from there.
bool SettlePinned(uintptr_t e, const char* why) {
    if (!e || e != g_standingPair.load() || e != g_re9Pinned.load()) return false;
    g_standingPair = 0;
    g_pairLockDrop = e;
    g_pairVictim = 0;
    float hips[3]{}, at[3]{}, front[3]{};
    uintptr_t joints = 0;
    uint8_t second = 0xFF;
    if (HipsWorld(e, hips) && mem::SafeRead(reinterpret_cast<void*>(e + 0x30), at, sizeof(at))) {
        float place[3] = { hips[0], at[1], hips[2] };
        ClearOfRe9Wall(e, place);
        PlaceUnit(e, place);
        mem::SafeWrite(reinterpret_cast<void*>(e + 0x30), place, sizeof(place));
    }
    if (mem::Read(e + 0x318, joints) && joints) {
        const uintptr_t first = joints + (mem::Read(joints + 0x90 + 7, second) && second == 0 ? 0x90 : 0);
        if (mem::SafeRead(reinterpret_cast<void*>(first + 0x90 + 0x70), front, sizeof(front)) && std::hypot(front[0], front[2]) > 0.1f) {
            const float yaw = std::atan2(front[0], front[2]);
            const float quat[4] = { 0.0f, std::sin(yaw * 0.5f), 0.0f, std::cos(yaw * 0.5f) };
            mem::SafeWrite(reinterpret_cast<void*>(e + 0x40), quat, sizeof(quat));
        }
    }
    g_thrownLethal = false;
    if (g_thrownUnit.load() == e) ReleaseThrown(true);
    g_re9FinisherAsked = 0;
    LOG("wesker moves: the pinned %08X let go (%s)", static_cast<unsigned>(e), why);
    return true;
}

// Research (2026-11-19): a Majini's motions after RE9's axe counter let it go (its DmgKnee's motions, frames and lengths).
std::atomic<uintptr_t> g_kneelWatch{ 0 };
std::atomic<DWORD> g_kneelWatchTick{ 0 };
void TickKneelWatch() {
    static uint32_t last = 0;
    static float lastFrame = 0.0f;
    const uintptr_t e = g_kneelWatch.load();
    if (!e) return;
    uint32_t motion = 0, action = 0;
    float frame = 0.0f, len = 0.0f;
    bool alive = false;
    for (uintptr_t u : actors::Enemies()) alive = alive || u == e;
    if (!alive || static_cast<int32_t>(GetTickCount() - g_kneelWatchTick.load()) > 6000 || !mem::Read(e + 0x384, motion)) {
        g_kneelWatch = 0;
        last = 0;
        return;
    }
    mem::Read(e + 0x10E0, action);
    mem::Read(e + 0x398, frame);
    mem::Read(e + 0x39C, len);
    if (motion != last) {
        LOG("kneel research: %08X action %X motion %X from frame %.0f (length %.0f); the previous one left at frame %.0f", static_cast<unsigned>(e),
            action, motion & 0xFFFF, frame, len, lastFrame);
        last = motion;
    }
    lastFrame = frame;
}

void TickAxeHeld() {
    const DWORD now = GetTickCount();
    for (AxeHeld& h : g_axeHeld) {
        const uintptr_t e = h.unit.load();
        if (!e) continue;
        bool alive = false;
        for (uintptr_t u : actors::Enemies()) alive = alive || u == e;
        int16_t health = 0;
        uint32_t action = 0, motion = 0;
        uint16_t mode = 0;
        if (!alive || !mem::Read(e + 0x1364, health) || health <= 0 || !mem::Read(e + 0x10E0, action) || !mem::Read(e + 0x384, motion)) {
            DropAxeHeld(e);
            continue;
        }
        if (h.rising.load()) {  // until it stands (its rise's action and motion left; 0.4 s for its request to start)
            if ((action != 0x70 || (motion & 0xFFFF) != kKneelRiseMotion) && static_cast<int32_t>(now - h.tick.load()) > 400) {
                DropAxeHeld(e);
                ClearEnemyWeaponLeft(e);  // the long weapon's: back in its right hand once it stands (user, 2026-11-19)
                LOG("wesker moves: %08X risen after RE9's axe counter (action %X, motion %X): no Finisher prompt any more", static_cast<unsigned>(e),
                    action, motion & 0xFFFF);
            }
            continue;
        }
        if (static_cast<int32_t>(now - h.tick.load()) >= static_cast<int32_t>(kAxeHeldMs)) {
            const bool rose = RiseFromKnees(e);
            LOG("wesker moves: %08X held by RE9's axe counter let go: its rise from the knees %s", static_cast<unsigned>(e), rose ? "asked" : "refused");
            continue;
        }
        if (action != 0x9C) {  // taken by something else (a hit, its AI): no longer held
            DropAxeHeld(e);
            LOG("wesker moves: %08X no longer held by RE9's axe counter (action %X)", static_cast<unsigned>(e), action);
            continue;
        }
        if ((motion & 0xFFFF) != (h.loop.load() & 0xFFFF) && mem::Read(e + 0x38A, mode)) UnitSetMotion(e, 0, h.loop.load(), 0.0f, mode, 0.0f);
    }
}

// Research (user, 2026-11-19: "the zombie is still teleported with its back to me at the end of the escape"): a standing end's unit,
// every 100 ms for 1.5 s - its action / motion / frame, its quaternion's yaw, its world yaw +0x1024, its pelvis's way, player 1's.
std::atomic<uintptr_t> g_yawWatch{ 0 };
std::atomic<DWORD> g_yawWatchTick{ 0 };
void TickYawWatch() {
    const uintptr_t e = g_yawWatch.load();
    if (!e) return;
    static DWORD last = 0;
    const DWORD now = GetTickCount();
    if (static_cast<int32_t>(now - g_yawWatchTick.load()) > 1500) {
        g_yawWatch = 0;
        return;
    }
    if (now - last < 100) return;
    last = now;
    uint32_t action = 0, motion = 0;
    float frame = 0.0f, q[4]{}, world = 0.0f, body = 0.0f, me[3]{}, at[3]{};
    mem::Read(e + 0x10E0, action);
    mem::Read(e + 0x384, motion);
    mem::Read(e + 0x398, frame);
    mem::SafeRead(reinterpret_cast<void*>(e + 0x40), q, sizeof(q));
    mem::Read(e + 0x1024, world);
    const bool known = BodyYaw(e, body);
    const uintptr_t p = actors::Player(0);
    const bool placed = p && mem::SafeRead(reinterpret_cast<void*>(p + 0x30), me, sizeof(me)) &&
                        mem::SafeRead(reinterpret_cast<void*>(e + 0x30), at, sizeof(at));
    constexpr float kDeg = 180.0f / 3.14159265f;
    LOG("yaw research: %08X action %X motion %X frame %.0f: quat %.0f, +1024 %.0f, pelvis %s%.0f, towards player 1 %.0f", static_cast<unsigned>(e),
        action, motion & 0xFFFF, frame, 2.0f * std::atan2(q[1], q[3]) * kDeg, world * kDeg, known ? "" : "? ", body * kDeg,
        placed ? std::atan2(me[0] - at[0], me[2] - at[2]) * kDeg : 0.0f);
}

void TickThrown() {
    TickYawWatch();
    TickPairLock();
    TickKneelWatch();
    TickEnemyWeaponsLeft();
    TickAxeHeld();
    TickLedgeKick();
    const uintptr_t e = g_thrownUnit.load(std::memory_order_relaxed);
    if (!e) return;
    bool alive = false;
    for (uintptr_t u : actors::Enemies()) alive = alive || u == e;
    uint32_t action = 0;
    // Leon's knife escape ends standing (user, 2026-11-12: "after the knife escape the enemies freeze, then teleport to the ground; dead they
    // play the death on the ground, else they get up - in a knife escape they end standing: dead, the standing death at the animation's end;
    // alive, back to normal from where they are"): at its side's last frame (or its motion gone) its unit put under its hips and turned to its
    // body (the side's body is 58 cm ahead of its origin, facing it back), then its Wait (a RiseFaceDown asked next becomes its Wait too), or
    // dead its standing death (DeadFaceDown carrying DeadNormal2's 0x551 from its start, as the machete disarm's kneeling death). Its deaths
    // and getups are refused while its side plays (EnemyRequest).
    if (alive && e == g_standingPair.load()) {
        uint32_t m = 0;
        float f = 0.0f, len = 0.0f;
        const bool onPair = mem::Read(e + 0x384, m) && (m & 0xFFFF) == (g_pairMotion.load() & 0xFFFF);
        // RE9's wall kick survived (its "_down" side, 33-43 odd: pinned against the wall): once player 1 is free (his move cut after the
        // kick, CombatMove::end) and the kick is over, the Majini staggered with the game's own prompt there, open to the finisher (a stamp:
        // Re9PinnedNow) - user, 2026-11-17: "if the enemy survives the animation where it is pinned to the wall, it must be open to a
        // finisher as in RE9". The kick's part of each side: tools/re9_wall_pairs.py (the zombie's kick motion).
        const int side = g_pairMotionVictim.load();
        const bool re9Down = side >= 33 && side <= 43 && (side % 2) == 1;
        // RE9's axe counters (136-140): the zombie on its knees at its side's end, held there the same way (its last frames looped) with the
        // Finisher prompt (user, 2026-11-19: "leave the Majini in the RE9 zombie's waiting pose when countered").
        const bool axeParried = side == 136 || side == 138 || side == 140;
        float sideLen = 0.0f;
        if (axeParried) mem::Read(e + 0x39C, sideLen);
        static constexpr float kKickFrames[6] = { 71.0f, 88.0f, 89.0f, 84.0f, 71.0f, 95.0f };
        // The axe's: on its knees at 100, the long weapon's (136, kicked down) settled at 170.
        const float kickEnd = re9Down       ? kKickFrames[(side - 33) / 2]
                              : side == 136 ? 160.0f
                              : axeParried  ? std::min(100.0f, std::max(0.0f, sideLen - 40.0f))
                                            : 0.0f;
        const bool re9Free = (re9Down || axeParried) && onPair && mem::Read(e + 0x398, f) && f >= kickEnd + 10.0f &&
                             (!g_active.move || g_active.cut);
        int16_t pinnedHealth = 0;
        if (re9Free && axeParried && mem::Read(e + 0x1364, pinnedHealth) && pinnedHealth > 0) {
            const int i = side == 136 ? 0 : side == 138 ? 1 : 2;
            const uint32_t loop = PairSideMotion(e, kAxeHeldLoopSlot + i);
            float hips[3]{}, at[3]{}, q[4]{};
            uint16_t mode = 0;
            if (loop && HipsWorld(e, hips) && mem::SafeRead(reinterpret_cast<void*>(e + 0x30), at, sizeof(at)) &&
                mem::SafeRead(reinterpret_cast<void*>(e + 0x40), q, sizeof(q)) && mem::Read(e + 0x38A, mode)) {
                if (g_pairLock.unit == e) {
                    UnmirrorPairVictim();
                    g_pairLock.unit = 0;
                }
                g_standingPair = 0;
                g_pairVictim = 0;
                if (g_thrownUnit.load() == e) ReleaseThrown(true);  // its collisions back
                const float yaw = 2.0f * std::atan2(q[1], q[3]) + kAxeHeldYaw[i] * 3.14159265f / 180.0f;
                const float place[3] = { hips[0], at[1], hips[2] };
                const float quat[4] = { 0.0f, std::sin(yaw * 0.5f), 0.0f, std::cos(yaw * 0.5f) };
                PlaceUnit(e, place);
                mem::SafeWrite(reinterpret_cast<void*>(e + 0x30), place, sizeof(place));
                mem::SafeWrite(reinterpret_cast<void*>(e + 0x40), quat, sizeof(quat));
                const bool looped = UnitSetMotion(e, 0, loop, 0.0f, mode, 0.0f);
                int slot = 0;
                for (int k = 0; k < static_cast<int>(std::size(g_axeHeld)); ++k)
                    if (!g_axeHeld[k].unit.load()) {
                        slot = k;
                        break;
                    }
                g_axeHeld[slot].loop = loop;
                g_axeHeld[slot].tick = GetTickCount() | 1;
                g_axeHeld[slot].rising = false;
                g_axeHeld[slot].unit = e;
                LOG("wesker moves: %08X countered by RE9's axe: held on its knees (its own loop %s, place %d), the Finisher prompt on it",
                    static_cast<unsigned>(e), looped ? "set" : "refused", slot);
            }
            return;
        }
        if (re9Free && e != g_re9Pinned.load() && mem::Read(e + 0x1364, pinnedHealth) && pinnedHealth > 0) {
            const DWORD now = GetTickCount();
            g_re9PinnedTick = now ? now : 1;
            g_re9PinnedBack = re9Down && side >= 39;  // the kicks from behind: its face to the wall, player 1 behind it
            g_re9PinnedAxe = axeParried;
            g_re9Pinned = e;
            // Its loop under its body (kRe9PinnedLoopSlot): the pair's lock let go, the unit under its hips and turned to its body.
            const int i = re9Down ? (side - 33) / 2 : 0;
            const uint32_t loop = re9Down ? PairSideMotion(e, kRe9PinnedLoopSlot + i) : 0;  // the axe counters: their side's last frames
            float hips[3]{}, at[3]{}, q[4]{};
            uint16_t mode = 0;
            bool looped = false;
            if (loop && HipsWorld(e, hips) && mem::SafeRead(reinterpret_cast<void*>(e + 0x30), at, sizeof(at)) &&
                mem::SafeRead(reinterpret_cast<void*>(e + 0x40), q, sizeof(q)) && mem::Read(e + 0x38A, mode)) {
                if (g_pairLock.unit == e) {
                    UnmirrorPairVictim();
                    g_pairLock.unit = 0;
                }
                const float yaw = 2.0f * std::atan2(q[1], q[3]) + kRe9PinnedYaw[i] * 3.14159265f / 180.0f;
                const float place[3] = { hips[0], at[1], hips[2] };
                const float quat[4] = { 0.0f, std::sin(yaw * 0.5f), 0.0f, std::cos(yaw * 0.5f) };
                PlaceUnit(e, place);
                mem::SafeWrite(reinterpret_cast<void*>(e + 0x30), place, sizeof(place));
                mem::SafeWrite(reinterpret_cast<void*>(e + 0x40), quat, sizeof(quat));
                looped = UnitSetMotion(e, 0, loop, 0.0f, mode, 0.0f);
                if (looped) {
                    g_re9PinnedLoop = loop;
                    g_pairMotion = loop;
                    g_thrownMotion = loop;
                    f = 0.0f;
                }
            }
            LOG("wesker moves: %08X %s (frame %.0f): held pinned, the Finisher prompt on it (%s)", static_cast<unsigned>(e),
                axeParried ? "countered by RE9's axe" : "survives RE9's wall kick", f,
                looped ? "its loop under its body" : axeParried ? "its side's last frames looped" : "its pair's pose, the loop refused");
        }
        const bool pressed = (re9Down || axeParried) && e == g_re9FinisherAsked.load();
        const bool pinned = (re9Down || axeParried) && e == g_re9Pinned.load() &&
                            (pressed || static_cast<int32_t>(GetTickCount() - g_re9PinnedTick.load()) < static_cast<int32_t>(Re9PinnedHoldMs()));
        // Its still part looped (the "_down" side barely moves) while it waits; its own loop under its body loops by itself.
        uint32_t nowMotion = 0;
        const bool onLoop = onPair && g_re9PinnedLoop.load() && mem::Read(e + 0x384, nowMotion) &&
                            (nowMotion & 0xFFFF) == (g_re9PinnedLoop.load() & 0xFFFF);
        if (pinned && onPair && !onLoop && mem::Read(e + 0x39C, len) && len > 0.0f && f >= len - 4.0f) {
            const float back = kickEnd + 20.0f;
            mem::Write(e + 0x398, back);
            f = back;
        }
        // The Finisher pressed and no blow landed on it 2.5 s later: let go, staggered (its finisher missed or cut).
        if (pressed && static_cast<int32_t>(GetTickCount() - g_re9PressTick.load()) > 2500) {
            if (SettlePinned(e, "no blow landed")) ForceMajiniState(e, 0);
            return;
        }
        // Not before its side is set (2026-11-19: the axe counter's Majini was let go at its frame 0 / 0, the pair's first update).
        const bool starting = g_active.move && g_active.move->victim >= 0 && static_cast<int32_t>(GetTickCount() - g_active.start) < 500;
        const bool ended = (!onPair && !starting) ||
                           (!pinned && (onLoop || (mem::Read(e + 0x398, f) && mem::Read(e + 0x39C, len) && len > 0.0f && f >= len - 1.5f)));
        if (ended) {
            g_standingPair = 0;
            if (g_pairLock.unit == e) {
                UnmirrorPairVictim();
                g_pairLock.unit = 0;
            }
            g_pairVictim = 0;
            if (g_pairDying.load() == e) g_pairDying = 0;
            // A puppet's (Mendez's side on the Executioner): out of the puppet's phases first, no getup.
            const bool puppet = e == g_puppet.load();
            const PuppetClass* const puppetClass = puppet ? g_puppetClass.load() : nullptr;
            if (puppet) EndPuppet(e, "its pair's side ends standing");
            float hips[3]{}, at[3]{}, front[3]{};
            uintptr_t joints = 0;
            uint8_t second = 0xFF;
            if (HipsWorld(e, hips) && mem::SafeRead(reinterpret_cast<void*>(e + 0x30), at, sizeof(at))) {
                float place[3] = { hips[0], at[1], hips[2] };
                ClearOfRe9Wall(e, place);
                PlaceUnit(e, place);
            }
            if (mem::Read(e + 0x318, joints) && joints) {
                const uintptr_t first = joints + (mem::Read(joints + 0x90 + 7, second) && second == 0 ? 0x90 : 0);
                // Its way from its thighs (user, 2026-11-19: "still teleported with its back to me at the end of the escape" - logged: in the
                // game's Wait its pelvis's z axis points 193 degrees off its unit's way, in the converted sides it points ahead): the
                // right thigh (id 16) to the left one (id 20) turned a quarter round; else its pelvis.
                float rightThigh[3]{}, leftThigh[3]{};
                const bool thighs = JointWorldById(e, 16, rightThigh) && JointWorldById(e, 20, leftThigh) &&
                                    std::hypot(rightThigh[0] - leftThigh[0], rightThigh[2] - leftThigh[2]) > 5.0f;
                if (thighs) {
                    const float lx = rightThigh[0] - leftThigh[0], lz = rightThigh[2] - leftThigh[2];
                    front[0] = lz;
                    front[1] = 0.0f;
                    front[2] = -lx;
                }
                if ((thighs || mem::SafeRead(reinterpret_cast<void*>(first + 0x90 + 0x70), front, sizeof(front))) && std::hypot(front[0], front[2]) > 0.1f) {
                    const float yaw = std::atan2(front[0], front[2]);
                    const float quat[4] = { 0.0f, std::sin(yaw * 0.5f), 0.0f, std::cos(yaw * 0.5f) };
                    float earlier[4]{};
                    mem::SafeRead(reinterpret_cast<void*>(e + 0x40), earlier, sizeof(earlier));
                    LOG("yaw research: %08X its quaternion before the end %.0f deg", static_cast<unsigned>(e), 2.0f * std::atan2(earlier[1], earlier[3]) * 57.2958f);
                    mem::SafeWrite(reinterpret_cast<void*>(e + 0x40), quat, sizeof(quat));
                    // Its world yaw too (+0x1024, as a player's: read live 2026-11-19, every enemy's equals its quaternion's yaw): the game
                    // rebuilds the quaternion from it (user: "once the animation is over it teleports with its back to me").
                    float before[4]{}, beforeWorld = 0.0f;
                    mem::SafeRead(reinterpret_cast<void*>(e + 0x40), before, sizeof(before));
                    mem::Read(e + 0x1024, beforeWorld);
                    mem::Write(e + 0x1024, yaw);
                    float pelvis = 0.0f;
                    BodyYaw(e, pelvis);
                    LOG("yaw research: %08X standing end: its way %.0f deg (%s), its pelvis %.0f, its quaternion was %.0f, +1024 %.0f",
                        static_cast<unsigned>(e), yaw * 57.2958f, thighs ? "its thighs" : "its pelvis", pelvis * 57.2958f,
                        2.0f * std::atan2(before[1], before[3]) * 57.2958f, beforeWorld * 57.2958f);
                    g_yawWatchTick = GetTickCount() | 1;
                    g_yawWatch = e;
                }
            }
            int16_t health = 1;
            mem::Read(e + 0x1364, health);
            g_thrownLethal = false;  // not killed lying by ReleaseThrown
            ReleaseThrown(true);
            if (e == g_re9Pinned.load()) g_re9Pinned = 0;  // let go without its finisher: back to the fight (its 5 s over)
            if (health > 0 && axeParried && IsMajiniEnemy(e)) {
                // RE9's axe counter let go without its finisher (user, 2026-11-19: "it plays a stagger when it should rise from its knees, the
                // Majini have a native one"): its leg damage DmgLeg 0x70 (a leg hit, part kind 7) from its kneeling motion 0x526, the game's
                // own rise at its end.
                // Its knees on the floor (user, 2026-11-19: "not the one holding its leg: the one where its knees really touch the ground,
                // only its rising part"): its DmgKnee 0x71; its motions logged for 6 s (research: its rise's motion and frame).
                // DmgKnee 0x71 fell on its face then rose from there (logged): the trainer's kneeling state 14 instead (DmgLeg 0x70 as after a
                // leg shot, the RE6 slide's kneel), its motions logged (research: its rise).
                // The leg shot's kneel 0x520 from its rise (RiseFromKnees).
                const bool asked = RiseFromKnees(e);
                LOG("wesker moves: %08X let go on its knees after RE9's axe counter: its rise from the knees %s", static_cast<unsigned>(e),
                    asked ? "asked" : "refused");
                if (e == g_re9Pinned.load()) g_re9Pinned = 0;
                return;
            }
            if (health > 0) {
                int wait = PlayerActionNamed(e, "cEm10ActWait");
                if (wait < 0) wait = PlayerActionNamed(e, "cEm20ActWait");
                if (wait < 0 && puppet) wait = 0x00;
                const DWORD now = GetTickCount();
                g_jill2SurvivorSince = now ? now : 1;
                g_jill2Survivor = e;
                g_escapeCooldownSince = now ? now : 1;
                g_escapeCooldownUnit = e;
                const bool asked = wait >= 0 && RequestEnemy(e, static_cast<uint32_t>(wait));
                LOG("wesker moves: %08X ends Leon's knife escape standing at its frame %.0f / %.0f: its Wait %X %s", static_cast<unsigned>(e), f, len,
                    wait, asked ? "asked" : "refused");
            } else if (puppetClass) {  // its own death, standing
                const bool asked = RequestEnemy(e, static_cast<uint32_t>(puppetClass->die));
                LOG("wesker moves: %s %08X dead at the end of its pair's side: its death %X %s", puppetClass->name, static_cast<unsigned>(e),
                    puppetClass->die, asked ? "asked" : "refused");
            } else {
                g_corpseNativeStart = 0.0f;
                g_corpseNativeMotion = 0x551;
                g_corpseNative = e;
                const bool asked = RequestEnemy(e, 0x8E);
                if (!asked) {
                    g_corpseNativeMotion = 0;
                    g_corpseNative = 0;
                }
                LOG("wesker moves: %08X dead at the end of Leon's knife escape: its standing death %s", static_cast<unsigned>(e),
                    asked ? "asked" : "refused");
            }
            return;
        }
    }
    // An RE4 pair's side killed at the blow: its corpse plays the pair's fall to its end, out of the collisions (and
    // player 1's contacts) meanwhile.
    if (alive && e == g_pairDying.load(std::memory_order_relaxed)) {
        uint32_t m = 0;
        float f = 0.0f, len = 0.0f;
        const bool onPair = mem::Read(e + 0x384, m) && ((m & 0xFFFF) == (g_pairMotion.load() & 0xFFFF) ||
                                                        (g_pairMotionAlt.load() && (m & 0xFFFF) == (g_pairMotionAlt.load() & 0xFFFF)));
        // The machete disarm's victim killed (user, 2026-11-10: "its side is the one where it survives: it pulls the weapon out of its back
        // and gets up"; "the Majini's standing death falls to its knees before its belly: cut its start"): at its side's frame 232, on its
        // knees before it rises, its standing death cEm10ActDeadNormal2 (its init RVA 0x824C50 plays 0x551: on its knees on frames 32-72,
        // lying by 100) from frame 76, a native death to its end (research/re6_special_counters/em10_curve.py).
        static uintptr_t kneelTried = 0;  // once per corpse: refused, it goes on as the others (not left frozen)
        if (onPair && e != kneelTried && g_pairCorpseVictim.load() == kRe6PairVictim + 169 && IsMajiniEnemy(e) && mem::Read(e + 0x398, f) &&
            f >= 232.0f) {
            kneelTried = e;
            // DeadNormal2 itself is refused there (logged at the kill and at its knees: "its death refused"), the lying deaths not: DeadFaceDown
            // 0x8E asked, its motion replaced by DeadNormal2's 0x551 from frame 76 (on its knees, then down on its belly).
            // Turned to where its body faces (user, 2026-11-10: "the side turns it sideways in the hold and the death makes it fall in front: not
            // the way the animation means it to fall"): the pair kept its unit's yaw while the side turned its body, and the death falls along the
            // unit's facing. The pelvis's front (the joint after the hips, as LyingOnBack), flattened, is its yaw; its origin is already under its
            // hips (the victim sides are re-rooted there). The lock let go first: it writes the pair's yaw every frame.
            {
                uintptr_t joints = 0;
                uint8_t second = 0xFF;
                float front[3]{};
                if (mem::Read(e + 0x318, joints) && joints) {
                    const uintptr_t first = joints + (mem::Read(joints + 0x90 + 7, second) && second == 0 ? 0x90 : 0);
                    if (mem::SafeRead(reinterpret_cast<void*>(first + 0x90 + 0x70), front, sizeof(front)) && std::hypot(front[0], front[2]) > 0.1f) {
                        if (g_pairLock.unit == e) {
                            g_pairLock.mirrored = false;  // the death's motion comes with its own mode
                            g_pairLock.unit = 0;
                        }
                        const float yaw = std::atan2(front[0], front[2]);
                        const float quat[4] = { 0.0f, std::sin(yaw * 0.5f), 0.0f, std::cos(yaw * 0.5f) };
                        mem::SafeWrite(reinterpret_cast<void*>(e + 0x40), quat, sizeof(quat));
                        // Its native fall from the knees carries it forward (user, 2026-11-10: "it falls a little further than where it
                        // kneels, as if it went 20 cm forward in its native fall"): its origin kKneelFallBack cm back along that facing.
                        constexpr float kKneelFallBack = 40.0f;  // then "another 20 cm back" (40)
                        float at[3]{};
                        if (mem::SafeRead(reinterpret_cast<void*>(e + 0x30), at, sizeof(at))) {
                            at[0] -= std::sin(yaw) * kKneelFallBack;
                            at[2] -= std::cos(yaw) * kKneelFallBack;
                            mem::SafeWrite(reinterpret_cast<void*>(e + 0x30), at, sizeof(at));
                        }
                        LOG("wesker moves: %08X turned to its body's facing (%.0f degrees) for its death, %.0f cm back", static_cast<unsigned>(e),
                            yaw * 57.2958f, kKneelFallBack);
                    }
                }
            }
            const int die = 0x8E;
            g_corpseNativeStart = 76.0f;
            g_corpseNativeMotion = 0x551;
            g_corpseNative = e;
            const bool asked = RequestEnemy(e, static_cast<uint32_t>(die));
            if (!asked) g_corpseNativeMotion = 0;
            LOG("wesker moves: %08X killed by the machete disarm: DeadFaceDown %X with the kneeling death 551 from its knees %s",
                static_cast<unsigned>(e), die, asked ? "asked" : "refused");
            if (asked) {
                g_pairDying = 0;
                return;
            }
            g_corpseNative = 0;
        }
        // Lying already, a second after the blow: no longer (user: "a very long time on the ground" - the throat cut's side is 314
        // frames, the corpse played it from frame 80 until the 10 s cap).
        // Flat and still for 0.4 s (user: "after Chris's RE6 Leg Back the enemy died on its back though its fall ends on its belly": it
        // lay low on its back a moment before rolling over), its side taken as it is then.
        float hip = 0.0f, facing = 0.0f;
        LyingOnBack(e, &hip, &facing);  // its hips' height above its origin; its pelvis's facing (> 0.6 on its back, < -0.6 belly)
        static uintptr_t stillUnit = 0;
        static float stillFacing = 0.0f;
        static DWORD stillSince = 0;
        const DWORD tick = GetTickCount();
        if (e != stillUnit || std::fabs(facing - stillFacing) > 0.08f || hip <= 0.0f || hip >= 35.0f || std::fabs(facing) < 0.6f) {
            stillUnit = e;  // its facing compared with the one it had when it was first seen still (a slow roll adds up)
            stillFacing = facing;
            stillSince = tick;
        }
        const bool lying = static_cast<int32_t>(tick - g_pairCorpseTick.load()) > 1000 && static_cast<int32_t>(tick - stillSince) > 400;
        if (onPair && !lying && mem::Read(e + 0x398, f) && mem::Read(e + 0x39C, len) && f < len - 1.0f &&
            static_cast<int32_t>(GetTickCount() - g_thrownSince.load(std::memory_order_relaxed)) < 10000)
            return;
        mem::Read(e + 0x398, f);
        mem::Read(e + 0x39C, len);
        g_pairDying = 0;
        // The fall over, its death's own motion (user, 2026-11-10, Mercenaries: "after the knife's throat cut the enemy stays stuck on
        // the ground and does not despawn", "the same with Ada's Leg Back; not in the campaign": logged, the corpse in DeadFaceUp 0x8D
        // on the pair's side C4, ended, for over a minute - the game's end of a corpse never came with that motion): the death asked
        // again, its own lying motion realigned under the body (PairLyingRealign), as Jill's throw's corpses.
        int16_t health = 1;
        // RE9's wall stamps (Re9WallSitting): the corpse left sitting against the wall in the story (its own lying death would snap it
        // flat: the pair's unit is far from its body); in Mercenaries its death as the others' (despawned).
        if (onPair && Re9WallSitting(g_pairCorpseVictim.load()) && !MercenariesNow()) {
            LOG("wesker moves: %08X's corpse stays sitting against the wall (RE9's stamp, frame %.0f / %.0f)", static_cast<unsigned>(e), f, len);
        } else if (onPair && IsMajiniEnemy(e) && mem::Read(e + 0x1364, health) && health <= 0) {
            const bool faceDown = LyingFaceDown(e);
            g_corpseFaceDown = faceDown;
            g_corpseRealign = e;
            const bool asked = RequestEnemy(e, faceDown ? 0x8E : 0x8D);
            if (!asked) g_corpseRealign = 0;
            LOG("wesker moves: %08X's corpse ends the pair's fall at its frame %.0f / %.0f: its own death on its %s %s",
                static_cast<unsigned>(e), f, len, faceDown ? "belly" : "back", asked ? "asked" : "refused");
        }
    }
    if (e == g_puppet.load() && g_puppetPhase.load() == 4 &&
        static_cast<int32_t>(GetTickCount() - g_puppetSince.load()) > 2000)
        EndPuppet(e, "its death never set a motion");
    // Jill's second throw killing its Majini (user, 2026-10-30: Chris's side has the victim get up, "il se relève puis
    // meurt, c'est bizarre"): the motion cut once it lies (its hips under 35 cm, past the first third of the motion), dead
    // where it lies; a survivor keeps the whole motion and gets up with it.
    uint32_t motion = 0;
    float frame = 0, length = 0, hip = 0, facing = 0;
    const bool jill2 = alive && mem::Read(e + 0x10E0, action) && action == 0x9C && mem::Read(e + 0x384, motion) &&
                       (motion & 0xFFFF) == kJill2VictimMotion && mem::Read(e + 0x398, frame) &&
                       mem::Read(e + 0x39C, length) && length > 0;
    if (jill2 && g_thrownLethal && frame > length * 0.3f) {
        LyingOnBack(e, &hip, &facing);
        if (hip > 0.0f && hip < 35.0f) {
            LOG("wesker moves: Jill's second throw killed %08X: its getup cut at frame %.0f / %.0f", static_cast<unsigned>(e),
                frame, length);
            ReleaseThrown(true);
            return;
        }
    }
    // A survivor gets up with Chris's side of the throw (user: "il peut se relever avec l'anim de victime"); its
    // BackHoldDmg then ended in RiseFaceDown 0x6B, back on the ground to get up again (user, 2026-10-31: "il se relève,
    // freeze, puis se téléporte au sol pour jouer son relevé"): its Wait at the motion's end, and that getup's request
    // made its Wait too (WeskerPuppetRequest).
    if (jill2 && !g_thrownLethal) {
        const DWORD now = GetTickCount();
        g_jill2SurvivorSince = now ? now : 1;
        g_jill2Survivor = e;
        if (frame >= length - 2.0f) {
            const int wait = PlayerActionNamed(e, "cEm10ActWait");
            LOG("wesker moves: Jill's second throw survived by %08X: up with its motion, its Wait %X", static_cast<unsigned>(e),
                wait);
            ReleaseThrown(true);
            if (wait >= 0) RequestEnemy(e, static_cast<uint32_t>(wait));
            return;
        }
    }
    // A survivor left in the pair's carrier action after its side ended (user, 2026-11-11: the second armed-zombie counter, "frozen
    // without dying", then "it teleported standing after more than 30 s"; logged: no way out of 0x9C, where another of these went on to
    // RiseFaceDown 0x6B by itself): half a second after its side's last frame, the game's RiseFaceDown asked.
    {
        static uintptr_t endedUnit = 0;
        static DWORD endedSince = 0;
        uint32_t m = 0;
        float f = 0.0f, len = 0.0f;
        int16_t health = 0;
        // An RE4 pair's survivor lying still (user, 2026-11-12: "after Leon's suplex the survivors stay on their belly and get up the right
        // way, but they do not react to the Ground on the floor" - logged: 2.4 s lying in the carrier, then its getup at once): its getup
        // asked as soon as it lies flat and still 0.4 s, a second after the move started - the game's getup (and its wait on the floor below
        // half health) takes the Ground. Not the sides ending standing (the knife escape) nor RE6's.
        static uintptr_t stillUnit = 0;
        static float stillFacing = 0.0f;
        static DWORD stillSince = 0;
        const int side = g_pairMotionVictim.load();
        bool lyingStill = false;
        // Not RE9's wall sides (27-50; user, 2026-11-17: "sometimes the enemies do not stay in their pair but are thrown instead" - a stamp's
        // zombie sits still at 1 health between its blows: its getup was asked, out of the pair, its last blow then a plain hit).
        // Nor RE9's axe sides (94-199; user, 2026-11-19: "the Grounds make the enemies fly when they should just die on the floor" - its
        // chop leaves it at full health until the axe is pulled out: its getup was asked, the killing blow then a plain hit's blow-off).
        if (alive && side >= 0 && side < kRe6PairVictim && !StandingEndPair(side) && !(side >= 27 && side <= 50) && !(side >= 94 && side <= 199)) {
            float hip = 0.0f, facing = 0.0f;
            LyingOnBack(e, &hip, &facing);
            const DWORD tick = GetTickCount();
            if (e != stillUnit || std::fabs(facing - stillFacing) > 0.08f || hip <= 0.0f || hip >= 35.0f || std::fabs(facing) < 0.6f) {
                stillUnit = e;
                stillFacing = facing;
                stillSince = tick;
            }
            lyingStill = static_cast<int32_t>(tick - g_thrownSince.load(std::memory_order_relaxed)) > 1000 &&
                         static_cast<int32_t>(tick - stillSince) > 400;
        }
        if (alive && mem::Read(e + 0x10E0, action) && action == 0x9C && IsMajiniEnemy(e) && mem::Read(e + 0x1364, health) && health > 0 &&
            mem::Read(e + 0x384, m) && (m & 0xFFFF) == (g_pairMotion.load() & 0xFFFF) && mem::Read(e + 0x398, f) &&
            mem::Read(e + 0x39C, len) && len > 0.0f && lyingStill && f < len - 1.0f) {
            stillUnit = 0;
            endedUnit = 0;
            // Its pair over (user, 2026-11-12: "I blew an enemy's head with a Ground after the suplex but it did not die, it fights
            // headless" - logged: the getup's wait holds the side's frame, the lock never saw its end and refused the head's DmgAppearPlaga
            // 0x84, and the Ground's hit before it).
            if (g_pairLock.unit == e) {
                UnmirrorPairVictim();
                g_pairLock.unit = 0;
            }
            const bool asked = RequestEnemy(e, 0x6B, 0);
            LOG("wesker moves: %08X lies still in the pair's carrier at its frame %.0f / %.0f: its RiseFaceDown %s", static_cast<unsigned>(e),
                f, len, asked ? "asked" : "refused");
        } else if (alive && mem::Read(e + 0x10E0, action) && action == 0x9C && IsMajiniEnemy(e) && mem::Read(e + 0x1364, health) &&
                   health > 0 && mem::Read(e + 0x384, m) && (m & 0xFFFF) == (g_pairMotion.load() & 0xFFFF) && mem::Read(e + 0x398, f) &&
                   mem::Read(e + 0x39C, len) && len > 0.0f && f >= len - 1.0f) {
            const DWORD tick = GetTickCount();
            if (endedUnit != e) {
                endedUnit = e;
                endedSince = tick;
            } else if (static_cast<int32_t>(tick - endedSince) > 500) {
                endedUnit = 0;
                const bool asked = RequestEnemy(e, 0x6B, 0);
                LOG("wesker moves: %08X still in the pair's carrier after its side: its RiseFaceDown %s", static_cast<unsigned>(e),
                    asked ? "asked" : "refused");
            }
        } else if (endedUnit == e) {
            endedUnit = 0;
        }
    }
    if (alive && (e == g_puppet.load() || (mem::Read(e + 0x10E0, action) && action == 0x9C))) {
        const uintptr_t p = actors::Player(0);
        float speed = 0;
        if (p && mem::Read(p + actors::off::Speed, speed) && speed > 0) mem::Write(e + actors::off::Speed, speed);
        return;
    }
    if (alive && static_cast<int32_t>(GetTickCount() - g_thrownSince.load(std::memory_order_relaxed)) < 300) return;
    if (alive) mem::Read(e + 0x10E0, action);
    ReleaseThrown(alive);
    LOG("wesker moves: %08X out of the throw (action %X)", static_cast<unsigned>(e), action);
}

// Jill's throw: player 1 invulnerable while she is caught (0x27 / 0x2A) and he plays his part (the event action
// 0x80000000 her Caught gives him), at least 1.5 s, at most 8 s. Not until she leaves Caught: Sheva holding her keeps
// her in it (user, 2026-10-24: after a throw Chris had no reaction to Wesker's attacks and could not be grabbed for a
// minute and a half).
void TickCaught() {
    if (!g_caught) return;
    uint32_t action = 0, playerAction = 0;
    int16_t health = 0;
    const uintptr_t p1 = actors::InGame() ? actors::Player(0) : 0;
    const bool caught = p1 && mem::Read(g_caught + 0x10E0, action) && (action == 0x27 || action == 0x2A);
    const bool playing = p1 && mem::Read(p1 + 0x10E0, playerAction) && playerAction == 0x80000000;
    if (playing) g_caughtPlayed = true;
    const DWORD elapsed = GetTickCount() - g_caughtStart;
    if (elapsed < 1500 || (caught && (playing || !g_caughtPlayed) && elapsed < 8000)) return;
    mem::Read(g_caught + 0x1364, health);
    LOG("wesker moves: Jill's throw over after %u ms (Jill action %X, player 1 action %X, health %d)",
        static_cast<unsigned>(elapsed), action, playerAction, health);
    g_caught = 0;
    if (!g_active.move) g_invulnerable = false;
}

// "Prise de dos : se libérer en appuyant" (licker.cpp, user 2026-10-30): a back grab escape missed, the Majini breaks
// player 1's neck - Chris's own neck break reversed (user: "inverser le neck break"). His neck break (Leg Back 0x39;
// the first version took Finisher Back 0x34 / 0x10E, user: "le neck break c'est Leg Back") plays his 0x110 (176
// frames) while its victim plays 0xF1D (281 frames), his own action list lent as its bank F (the victim's side of his
// event, forced_death.cpp). Here the Majini gets that list in its bank F and plays 0xF10
// through its BackHoldDmg 0x9C (the thrown-unit path of the SetMotion hook, as Jill's throw: collision off, contacts
// dropped, its speed player 1's), and player 1 plays his 0x11D through the moves' carrier, both from the Majini's origin
// and facing (the attacker's, as in his event). Lying at its end, he dies: health 0 and his action table's die_lie,
// whose motion (on his back: user, 2026-10-30, "the enemies end on their belly") becomes the victim's last frame. He
// cannot be hit nor grabbed meanwhile (WeskerMoveInvulnerable: another Majini's easier grab had cut the first one at
// 0.5 s, the camera spun and he died on his back at once).
// The played character's own neck break (user, 2026-10-31: "it only works with Chris, Wesker and the others play no
// victim's motion"): his melee row's move 9 (melee table entry +0x18 his side, +0x1C the victim's) when it is one -
// Chris's NECK TWIST 0x10 / 0x1D, Sheva's and Jill's NECK 0x0E / 0x1D. The others have another move there (Wesker's
// BLOW KICK, Barry's CHOP, Josh's BACK DROP...): Chris's action list is lent in their bank 1 meanwhile (given back
// 3 s after the kill), with his slots.
constexpr int kNeckBank = 0xF;
constexpr uint16_t kNeckAttacker = 0x10, kNeckVictim = 0x1D;  // Chris's
uint16_t g_neckAttacker = kNeckAttacker, g_neckVictim = kNeckVictim;  // render thread: this neck break's
void* g_neckOwnList = nullptr;   // player 1's own bank 1 list while Chris's is lent
uintptr_t g_neckListPlayer = 0;
DWORD g_neckRestoreAt = 0;       // when it is given back (0: not yet killed)
std::atomic<uintptr_t> g_neckKiller{ 0 };  // render thread
DWORD g_neckSince = 0;
float g_neckOrigin[3]{}, g_neckQuat[4]{};
bool g_neckPlayed = false;  // player 1's victim motion seen
// BackHoldDmg ends as after an escape, in RiseFaceDown 0x6B (the getup of a Majini thrown on its belly): standing after
// the neck break it was put lying at once (user, 2026-10-30: "il s'est téléporté par terre", its getup on the last
// frame before the game over's fade). That request becomes its Wait (cEm10ActWait) for the killer, 10 s at most.
std::atomic<uintptr_t> g_neckMajini{ 0 };
std::atomic<DWORD> g_neckMajiniSince{ 0 };
float g_neckLength = 281.0f;  // its frames (the last one kept by his death)

// A unit's action whose class is `name` (its table +0x10D0 count / +0x10DC objects), -1 if none.
int PlayerActionNamed(uintptr_t p, const char* name) {
    uint32_t count = 0;
    uintptr_t table = 0;
    if (!mem::Read(p + 0x10D0, count) || count > 0x200 || !mem::Read(p + 0x10DC, table) || !table) return -1;
    for (uint32_t i = 0; i < count; ++i) {
        uintptr_t object = 0;
        const char* cls = mem::Read(table + 4 * i, object) && object ? UnitClassName(object) : nullptr;
        if (cls && std::strcmp(cls, name) == 0) return static_cast<int>(i);
    }
    return -1;
}

void NeckBreakKill(uintptr_t p, const char* why) {
    g_neckKiller = 0;
    mem::Write<int16_t>(p + 0x1364, 0);
    const int die = PlayerActionNamed(p, "cPlAction_pl_act_die_lie");
    // Its motion: the victim's last frame, face down (the SetMotion hook's pending motion and start frame).
    g_pendingBegin = std::max(0.0f, g_neckLength - 1.0f);
    g_pendingMotion = (1u << 8) | g_neckVictim;
    const DWORD now = GetTickCount();
    g_pendingSince = now ? now : 1;
    if (g_neckOwnList) g_neckRestoreAt = (now + 3000) | 1;  // his own list back once the death's motion is set
    const bool asked = die >= 0 && RequestPlayer(p, static_cast<uint32_t>(die));
    if (!asked) g_pendingMotion = 0;
    LOG("back grab: player 1 killed by the Majini's neck break (%s; die_lie %X %s)", why, die, asked ? "asked" : "not asked");
}

void PlaceAt(uintptr_t unit, const float* pos, const float* quat, bool player) {
    mem::SafeWrite(reinterpret_cast<void*>(unit + 0x30), pos, 3 * sizeof(float));
    mem::SafeWrite(reinterpret_cast<void*>(unit + 0x40), quat, 4 * sizeof(float));
    if (!player) return;
    const float yaw = 2.0f * std::atan2(quat[1], quat[3]);
    mem::Write(unit + 0x1024, yaw);
    mem::Write(unit + 0x2A10, yaw);
}

void TickNeckBreak() {
    // Chris's list lent for a neck break: the player's own back (the same player, still holding Chris's there).
    if (g_neckOwnList && g_neckRestoreAt && static_cast<int32_t>(GetTickCount() - g_neckRestoreAt) >= 0) {
        const uintptr_t p = actors::InGame() ? actors::Player(0) : 0;
        if (p && p == g_neckListPlayer) SetBank(p, g_neckOwnList, 1);
        LOG("back grab: player 1's own action list back%s", p && p == g_neckListPlayer ? "" : " (another player now)");
        g_neckOwnList = nullptr;
        g_neckRestoreAt = 0;
    }
    const uintptr_t m = g_neckKiller.load(std::memory_order_relaxed);
    if (!m) return;
    const uintptr_t p = actors::InGame() ? actors::Player(0) : 0;
    if (!p) {
        g_neckKiller = 0;
        return;
    }
    const DWORD elapsed = GetTickCount() - g_neckSince;
    if (elapsed < 250) {  // both on the origin until their motions run (BackHoldDmg's init moves the Majini)
        PlaceAt(p, g_neckOrigin, g_neckQuat, true);
        PlaceAt(m, g_neckOrigin, g_neckQuat, false);
    }
    uint32_t motion = 0;
    float frame = 0, length = 0;
    mem::Read(p + 0x384, motion);
    mem::Read(p + 0x398, frame);
    mem::Read(p + 0x39C, length);
    if ((motion & 0xFFFF) == ((1u << 8) | g_neckVictim)) {
        g_neckPlayed = true;
        if (length > 0) g_neckLength = length;
        if (length > 0 && frame >= length - 2.0f) NeckBreakKill(p, "lying at the end of the victim's motion");
        return;
    }
    if (g_neckPlayed) NeckBreakKill(p, "the victim's motion left early");
    else if (elapsed > 1500) NeckBreakKill(p, "the victim's motion never came");
}

// ---- The trainer moves' hits on the limbs (user, 2026-10-31: "the zones are sometimes too big or too small, Jill's slide
// for one: make them like the native blows"). In a move's hit window an enemy is hit when one of player 1's limbs meets
// one of its hurt shapes - the game's own (type +0xC4 1, on +0xBD, in its list +0x1290: +4 shapes, +0x18 count), whose
// world box (+0x10 min, +0x20 max, their radius in) the game keeps on the body every frame. The limbs come from player
// 1's joints ([P+0x318], 0x90 each, count P+0x314: bone id byte 7, world position +0x80), numbered alike on every
// player skeleton (his hurt shapes' bones): right elbow 7, wrist 8; left C, D; right knee 0x11, ankle 0x12, toes 0x13;
// left 0x15, 0x16, 0x17. Not his own shapes: the invincibility puts their number to 0 and the game stops placing them.
// An enemy with no hurt shape on keeps the old zone (kReach / kArc / kHeight from his origin).
struct LimbPart {
    uint8_t from, to;  // bone ids (the same: a sphere)
    float radius;      // cm around the segment
    const char* name;
};
constexpr LimbPart kLimbParts[] = {
    { 0x07, 0x08, 15.0f, "right forearm" }, { 0x08, 0x08, 30.0f, "right fist" },
    { 0x0C, 0x0D, 15.0f, "left forearm" },  { 0x0D, 0x0D, 30.0f, "left fist" },
    { 0x11, 0x12, 15.0f, "right shin" },    { 0x12, 0x13, 25.0f, "right foot" },
    { 0x15, 0x16, 15.0f, "left shin" },     { 0x16, 0x17, 25.0f, "left foot" },
};

float BoxDistance(const float* point, const float* lo, const float* hi) {
    float d2 = 0.0f;
    for (int c = 0; c < 3; ++c) {
        const float out = point[c] < lo[c] ? lo[c] - point[c] : point[c] > hi[c] ? point[c] - hi[c] : 0.0f;
        d2 += out * out;
    }
    return std::sqrt(d2);
}

// The enemy's hurt boxes on (count of them in `boxes`); false if it has none (the old zone then).
int HurtBoxes(uintptr_t enemy, float (*boxes)[6], int most) {
    uintptr_t shapes = 0;
    uint32_t count = 0;
    if (!mem::Read(enemy + 0x1290 + 4, shapes) || !shapes || !mem::Read(enemy + 0x1290 + 0x18, count)) return 0;
    int found = 0;
    for (uint32_t i = 0; i < std::min<uint32_t>(count, 64) && found < most; ++i) {
        uintptr_t shape = 0;
        uint32_t type = 0;
        uint8_t on = 0;
        float* box = boxes[found];
        if (!mem::Read(shapes + 4 * i, shape) || !shape || !mem::Read(shape + 0xC4, type) || type != 1 ||
            !mem::Read(shape + 0xBD, on) || !on || !mem::SafeRead(reinterpret_cast<void*>(shape + 0x10), box, 12) ||
            !mem::SafeRead(reinterpret_cast<void*>(shape + 0x20), box + 3, 12))
            continue;
        bool valid = true;
        for (int c = 0; c < 3; ++c)
            valid = valid && std::isfinite(box[c]) && std::isfinite(box[c + 3]) && box[c] <= box[c + 3] &&
                    box[c + 3] - box[c] < 1000.0f;
        if (valid) ++found;
    }
    return found;
}

// The parts' end points in the world this frame.
struct LimbPoints {
    bool ok[std::size(kLimbParts)] = {};
    float a[std::size(kLimbParts)][3] = {}, b[std::size(kLimbParts)][3] = {};
};

LimbPoints ReadLimbs(uintptr_t p) {
    LimbPoints limbs;
    uintptr_t joints = 0;
    uint32_t count = 0;
    if (!mem::Read(p + 0x318, joints) || !joints || !mem::Read(p + 0x314, count)) return limbs;
    uintptr_t bone[0x20] = {};  // bone id -> its joint (the first one with it)
    for (uint32_t j = 0; j < std::min<uint32_t>(count, 0x100); ++j) {
        uint8_t id = 0;
        if (!mem::Read(joints + j * 0x90 + 7, id)) break;
        if (id < std::size(bone) && !bone[id]) bone[id] = joints + j * 0x90;
    }
    for (size_t k = 0; k < std::size(kLimbParts); ++k) {
        const uintptr_t from = bone[kLimbParts[k].from], to = bone[kLimbParts[k].to];
        limbs.ok[k] = from && to && mem::SafeRead(reinterpret_cast<void*>(from + 0x80), limbs.a[k], sizeof(limbs.a[k])) &&
                      mem::SafeRead(reinterpret_cast<void*>(to + 0x80), limbs.b[k], sizeof(limbs.b[k]));
    }
    return limbs;
}

// One of player 1's limbs in one of the enemy's hurt boxes: the part's name, nullptr if none; `zone` true when the enemy
// has no hurt box on (the old zone decides).
// `parts`: a mask of kLimbParts' indices (the striking limb only: the counters).
const char* LimbContact(const LimbPoints& limbs, uintptr_t enemy, bool& zone, uint32_t parts = 0xFF) {
    float boxes[32][6];
    const int count = HurtBoxes(enemy, boxes, 32);
    zone = count == 0;
    for (size_t k = 0; k < std::size(kLimbParts); ++k) {
        if (!limbs.ok[k] || !(parts & (1u << k))) continue;
        for (int s = 0; s <= 6; ++s) {  // points along the segment
            const float t = s / 6.0f;
            float point[3];
            for (int c = 0; c < 3; ++c) point[c] = limbs.a[k][c] + (limbs.b[k][c] - limbs.a[k][c]) * t;
            for (int i = 0; i < count; ++i)
                if (BoxDistance(point, boxes[i], boxes[i] + 3) <= kLimbParts[k].radius) return kLimbParts[k].name;
        }
    }
    return nullptr;
}

// The counter's blow, as the trainer's blows (user, 2026-11-01: "the enemy reacts before the contact; the zones as for
// the trainer's moves, their impact sound and the character's grunts"): from its window's start the played character's
// grunt, then the blow at the first contact of one of his limbs with its target's hurt shapes (LimbContact), with the
// native impact of a punch or a kick (by the limb: the played character's bank, as the trainer's own moves); an enemy
// without hurt shapes takes it at the motion's frame; past the window it missed.
bool g_counterSwung = false;  // render thread: its grunt played

void PlayCounterImpact(const char* limb) {
    const float gain = g_gruntGain.load(std::memory_order_relaxed);
    if (gain <= 0.0f) return;
    const bool punch = limb && (std::strstr(limb, "fist") || std::strstr(limb, "forearm"));
    PlayMoveSound("", 56, gain);
    PlayMoveSound("", punch ? 42 : 60, gain);
    PlayMoveSound("", punch ? 43 : 61, gain);
}

void TickCounterBlow(uintptr_t p, float frame) {
    const CounterMove& move = kCounters[g_counterVariant.load(std::memory_order_relaxed) == 1 ? 1 : 0];
    if (frame < move.from) return;
    if (!g_counterSwung) {
        g_counterSwung = true;
        PlayMoveGrunt(p);
    }
    const uintptr_t target = g_counterTarget.load();
    if (!g_counterPunchDue.load() || !target) return;
    if (frame > move.to) {
        g_counterPunchDue = false;
        LOG("wesker moves: the counter missed %08X (no contact by frame %.0f)", static_cast<unsigned>(target), move.to);
        return;
    }
    bool zone = false;
    // Played mirrored (layer 0's mode bit 0x100: a left-handed player, swaps.cpp ShapesWantMirror), the other side's limb.
    uint16_t mode = 0;
    uint32_t parts = move.parts;
    if (mem::Read(p + 0x380 + 0xA, mode) && (mode & 0x100))
        parts = ((parts & 0x33) << 2) | ((parts & 0xCC) >> 2);  // right forearm / fist / shin / foot <-> left
    const char* limb = LimbContact(ReadLimbs(p), target, zone, parts);
    if (!limb && !(zone && frame >= move.punch)) return;
    g_counterPunchDue = false;
    LOG("wesker moves: counter blow on %08X at frame %.0f (%s)", static_cast<unsigned>(target), frame,
        limb ? limb : "no hurt shape: its frame");
    LogCounterReach(p, target);
    PlayCounterImpact(limb);
    CounterPunchLands(target);
}

// Rebecca's duo move sprays fire from both hands (user, 2026-11-06: "she uses two sprays, one in each hand, so two
// flames"; the game makes them in its attack code from her melee entry +0x5C = 3, never run by a trainer move): her FIRE
// SPRAY's list pl1d14 (her borrowed Head Flash asks pl0014 at its start, 2026-11-06; pl1d09, taken first, is a body on
// fire: user) on her right hand, and its left-hand copy pl1d66 (tools/make_left_flame.py: the list hooks its jet to a
// joint itself, element record +0x3C - 9 the right hand -, the spawner's joint argument changes nothing; user: "she uses
// two sprays"), until frame 125 (her arms coming down). The list has its own delay
// of about a second before its jet (the game asks it at the FIRE SPRAY's start): made at frame 46, her spray's sound, the
// flame came a second late (user, 2026-11-06), so it is made at the move's start.
uint32_t g_moveFlames[2] = {};  // render thread
// The frame read when the move's motion is first seen can still be the previous motion's: the flames start at the next
// tick, once the move's own frames are read (still near its start).
const CombatMove* g_flameMove = nullptr;
float g_flamePart = 2.0f;

// The left-hand copy pl1d66 made by the trainer itself (user, 2026-11-06: "the mod will be shared: how will people
// recreate the left flame?" - every player owns the game): tools/make_left_flame.py's work on the player's own
// uPl07Eff.arc, written once to nativePC_MT\effect\efl\pl\pl1d\pl1d66.efl when it is missing. pl1d14 (an EFL: element
// count +0xC, its table at 0x20, 16 bytes each, the first dword's offset >> 8 from 0x20 leading to the element's first
// record): the elements on joint 9 / 8 (right hand / wrist, +0x3C) moved to 14 / 13 and turned 180 degrees about the
// joint's Y axis (place +0x30 (-x, y, -z), rotation +0x40 y180 x q). Game thread, at the duo move's first flame.
bool EnsureLeftFlameFile() {
    static int state = 0;  // 0 not tried, 1 there, 2 failed
    if (state) return state == 1;
    const std::wstring root = arc::GameDir() + L"\\nativePC_MT";
    const std::filesystem::path target = root + L"\\effect\\efl\\pl\\pl1d\\pl1d66.efl";
    std::error_code error;
    if (std::filesystem::exists(target, error)) {
        state = 1;
        return true;
    }
    std::vector<uint8_t> data;
    if (!arc::ReadEntry(root + L"\\Image\\Archive\\uPl07Eff.arc", "effect\\efl\\pl\\pl1d\\pl1d14", data) || data.size() < 0x20 ||
        std::memcmp(data.data(), "EFL\0", 4) != 0) {
        LOG("wesker moves: Rebecca's fire spray (uPl07Eff.arc, pl1d14) not read: no left-hand flame");
        state = 2;
        return false;
    }
    uint32_t count = 0;
    std::memcpy(&count, &data[0xC], 4);
    int changed = 0;
    for (uint32_t i = 0; i < count && 0x20 + 16 * (i + 1) <= data.size(); ++i) {
        uint32_t first = 0;
        std::memcpy(&first, &data[0x20 + 16 * i], 4);
        const size_t record = (first >> 8) + 0x20;
        if (record + 0x50 > data.size()) continue;
        uint32_t joint = 0;
        std::memcpy(&joint, &data[record + 0x3C], 4);
        if (joint != 9 && joint != 8) continue;
        joint = joint == 9 ? 14 : 13;
        std::memcpy(&data[record + 0x3C], &joint, 4);
        float place[3] = {}, q[4] = {};
        std::memcpy(place, &data[record + 0x30], sizeof(place));
        std::memcpy(q, &data[record + 0x40], sizeof(q));
        place[0] = -place[0];
        place[2] = -place[2];
        // (0, 1, 0, 0) x q, quaternions (x, y, z, w); 0 - v keeps a zero positive, as the Python tool writes it.
        const float turned[4] = { q[2], q[3], 0.0f - q[0], 0.0f - q[1] };
        std::memcpy(&data[record + 0x30], place, sizeof(place));
        std::memcpy(&data[record + 0x40], turned, sizeof(turned));
        ++changed;
    }
    std::filesystem::create_directories(target.parent_path(), error);
    std::ofstream file(target, std::ios::binary);
    if (!file || !file.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()))) {
        LOG("wesker moves: Rebecca's left-hand flame not written (pl1d66.efl)");
        state = 2;
        return false;
    }
    LOG("wesker moves: Rebecca's left-hand flame made (pl1d66.efl, %d of %u elements moved and turned)", changed, count);
    state = 1;
    return true;
}

void StopMoveFlames() {
    for (uint32_t& handle : g_moveFlames) {
        if (handle) StopGameEffect(handle);
        handle = 0;
    }
    g_flameMove = nullptr;
}

void TickMoveFlames(uintptr_t p, const CombatMove& move, float part) {
    if (std::strcmp(move.id, "melee.free_rebecca_tag_hook") != 0) return;
    constexpr float kTo = 125.0f / 156.0f;
    if (g_flameMove != &move) {
        g_flameMove = &move;
        g_flamePart = 2.0f;
    }
    // The second tick of the move, its frames its own - not a frame limit: the first loan after a trainer load installs
    // its hooks (about a second, 2026-11-06) and the move was past its start when its frames were first read.
    const bool started = g_flamePart <= 1.0f;
    g_flamePart = part;
    if (part >= kTo) {
        for (uint32_t& handle : g_moveFlames) {
            if (handle) StopGameEffect(handle);
            handle = 0;
        }
        return;
    }
    if (!started || g_moveFlames[0] || g_moveFlames[1]) return;
    g_moveFlames[0] = SpawnCharacterEffect(0x1D, 0x14, p, 0);
    if (EnsureLeftFlameFile()) g_moveFlames[1] = SpawnCharacterEffect(0x1D, 0x66, p, 0);
    LOG("wesker moves: Rebecca's flames on player 1's hands (%X, %X)", g_moveFlames[0], g_moveFlames[1]);
}

// RE6's dodges and slide (user, 2026-11-08): at their end he gets up, or stays down as long as the aim is held and shoots from
// the ground (the game's aim action, the ground pose on the hips and legs: Re6GroundLegs). Getting up later is the same choice.
int g_re6Ground = 0;        // 0 up, 1 lying, 2 ducked, 3 sliding with the aim held
// What plays under the aim (kind 3): 0-3 the dives forward / back / left / right, 4 the slide (user, 2026-11-08: "on the roll I cannot shoot until he is settled").
// aimFrame: the dives stay whole-body until their weapon is back in front (user, 2026-11-08: "not from the start, at one moment his head is upside down, but he must
// be able to shoot as soon as the weapon points forward"; measured from the hand's axis, and it stays there to the end).
struct Re6Layered { float frames; const char* move; float aimFrame; };
constexpr Re6Layered kRe6Layered[5] = { { 80.0f, "melee.free_re6_dodge_forward", 48.0f }, { 73.0f, "melee.free_re6_dodge_back", 10.0f },
                                        { 69.0f, "melee.free_re6_dodge_left", 56.0f }, { 69.0f, "melee.free_re6_dodge_right", 54.0f },
                                        { 109.0f, "melee.free_re6_slide", 0.0f } };
int g_re6LayeredWhich = 4;
// The frame each dive lands, its hips at the ground (forward, back, left, right; RE6's BhA BE / C0 / C2 / C4 read 2026-11-09): with the aim not
// held there he gets up at once (user: "in RE6 he gets up at once without the ground pose when I stop aiming, here he stops a second on the
// ground": the dives' last second is their slide and settling), with it held the dive goes on to its end and he stays down.
constexpr float kRe6DiveLanding[4] = { 42.0f, 42.0f, 42.0f, 48.0f };
std::atomic<DWORD> g_re6GroundMoveAsked{ 0 }, g_re6CrouchAsked{ 0 };  // the shortcuts' presses (GetTickCount | 1)
// RE4 remake's crouched locomotion (user, 2026-11-13: "start with the crouched locomotion"; "the crouch is the dodge key while aiming:
// I want that to crouch from now on, and aiming from the crouch aims crouched, which RE4 cannot: mix them"): the aim let go while ducked
// (RE6's frozen duck), he stays down with RE4 remake's crouched idle and walks (the game's idle / walk actions, their motions on layers
// 0-2 swapped: Re4rCrouchRemap); aiming again, RE6's duck under the aim; the crouch key again, or the run, stands him up.
std::atomic<bool> g_re4rCrouch{ false };    // "Marche accroupie (RE4 Remake)"
std::atomic<bool> g_crouchWalk{ false };    // crouched, out of the aim
// "Diagonales de marche (RE4 Remake)" (user, 2026-11-13): standing, walking diagonally against his facing, Leon's diagonal walks
// (re4r_crouch.lmt 13-16) for the game's walk (Re4rCrouchRemap) and under the aim (movement.cpp's aim walk).
std::atomic<bool> g_walkDiagonals{ false };
// The crouch's transitions under the aim (user, 2026-11-13: "with the animations it was much better: RE4 blends the descent or the rise with
// the walk"; before, "you forced an animation in place, I am very vulnerable in a fight"): standing still, Leon's switching_crouch (1) /
// switching_stand (2) on the legs (layer 7); a direction held, the crouched walk's legs at once (down) or the game's legs (up).
int g_crouchShift = 0;
ULONGLONG g_crouchShiftSince = 0;
ULONGLONG g_crouchShiftEnd = 0;  // when the transition's motion ends (its frames left at 60 a second), 0 not known yet
bool g_crouchShiftCut = false;   // walking: the layer cross-fading from the transition to the crouched walk
// The rise's end (user, 2026-11-13: "getting up it snaps nearly every time": the layer's whole-body mask goes at once whatever the blend):
// the layer's weight (+0x24) brought down to 0 over kRiseFadeMs while Leon's rise plays on it, the game's standing body coming up under
// it, then the layer given back (transition 3).
constexpr ULONGLONG kRiseFadeMs = 300;
ULONGLONG g_riseFadeSince = 0;
float g_riseFadeFrom = 1.0f;  // the layer's weight when the fade began (a fade-in may not have ended)
// Then (user: "nothing changed, he still snaps" - he moved or let go of the aim at once, cutting them): every change between standing and
// crouched blended over kCrouchBlend frames, the leg layer's under the aim (NextLegBlend), the whole body's out of it (Re4rCrouchRemap
// within kCrouchBlendMs of the change), walking or not.
constexpr float kCrouchBlend = 20.0f;
constexpr ULONGLONG kCrouchBlendMs = 700;
std::atomic<ULONGLONG> g_crouchBlendUntil{ 0 };
// Forward from the ground (user, 2026-11-09: "RE6's forward getup then a forward roll, a forward dash, which RE6 has not"): the getup forward (BhB 3E,
// 56 frames) then RE6's forward dive from its frame kDashDiveFrom, rising (hips at 75 cm; from 42, up at 94, "he runs a little before the dive", user).
constexpr float kDashDiveFrom = 30.0f;
// The ground shortcut's four directions faster (user, 2026-11-09: "the side rolls and the back dash seem slow next to my memory of RE6", x1.2,
// the forward getup and its dive too): player 1's unit time scale +0xFD4 times kRe6GroundSpeed while that move plays (the guard's way), given back after.
constexpr float kRe6GroundSpeed = 1.2f;
const CombatMove* g_re6Sped = nullptr;  // the move played faster
DWORD g_re6SpedSince = 0;
uintptr_t g_re6SpedPlayer = 0;
float g_re6SpedScale = 1.0f;  // his own before
bool g_re6ForwardDash = false;
DWORD g_re6ForwardDashSince = 0;  // the getup asked: the move may start a frame later
float g_re6SlideFrame = 0.0f;  // how far it got: the game resets the layer when the aim starts (user: "the slide repeats")
// RE6's slide pose until a shot (user, 2026-11-09, recorded in RE6: "the slide pose without aiming, one or two hands by the weapon, as long
// as I do not fire; the firing pose blended only when I fire"): the upper body plays re6_evade.lmt 48 / 49 (BhA / ArA C9) on the aim's three
// layers until the fire action 0x1E, then the slide's aim (31 / 34) to its end.
bool g_re6SlideShot = false;
float g_re6TurnStartYaw = 0.0f;  // the slide's half-turn: his facing at its start (logged at its end)
// The ground pose after a whole-body move (user, 2026-11-09: "during the half-turn the weapon goes up, so the switch to the ground pose
// jerks"): the aim's layers blended in over this many frames the first time (Re6EvadeEnded sets it).
float g_re6GroundEntryBlend = 0.0f;
constexpr float kTurnAimBlend = 18.0f;
// Then the aim's pitch (user, 2026-11-09: "Chris still aims too high during the half-turn, so if I aim low enough he snaps at the start of
// the ground pose"): the game weights the three aim layers by the pitch at once; the level pose on all three first (no pitch), then the
// up / down poses on layers 1 / 2 blended in over kPitchBlend frames.
ULONGLONG g_re6PitchFrom = 0;
constexpr ULONGLONG kLevelMs = 300;
constexpr float kPitchBlend = 14.0f;
constexpr uint16_t kRe6SlidePose = 48, kRe6SlideLong = 50;  // re6_evade.lmt: the pose (one hand; +1 two), the whole-body slide with two hands
// The knife's and the grenades' (user, 2026-11-09: "the half-turn with a grenade in hand uses the one-handed weapon pose"): RE6's KnA / BoA C9
// poses 55 / 56, their whole-body slides 57 / 58, their half-turns 53 / 54 (KnB / BoB 2D).
constexpr uint16_t kRe6SlidePoseKnife = 55, kRe6SlidePoseItem = 56, kRe6SlideKnife = 57, kRe6SlideItem = 58;
bool Re6SlidePoseSlot(uint16_t slot) {
    return slot == kRe6SlidePose || slot == kRe6SlidePose + 1 || slot == kRe6SlidePoseKnife || slot == kRe6SlidePoseItem;
}
// The slide's end (user, 2026-11-09: "the aim at the slide's end is not towards where I aim, so the switch to the ground pose jerks: let him
// orient his weapon where I aim as the aim's start does, one or two hands"): from its frame kSlideAimFrom the slide's aim, the game blending
// the pose into it over kSlideAimBlend frames, aimed when the ground pose comes (frame 0.97 x 109); that one blended in over kGroundAimBlend.
constexpr float kSlideAimFrom = 82.0f, kSlideAimBlend = 20.0f, kGroundAimBlend = 10.0f;
float g_moveBeginOverride = -1.0f;  // the next StartCombatMove's first frame (the slide's aim released, at the same point)
uint16_t g_re6GroundFrom = 0;  // the dodge he went down with
ULONGLONG g_re6GroundSince = 0;

uint32_t HeldMaskOf(uintptr_t p) {
    uintptr_t block = 0;
    uint32_t held = 0;
    return mem::Read(p + 0x2D64, block) && block && mem::Read(block + 0x220 + 0x51C, held) ? held : 0;
}

// The getup: by the direction held relative to his body (user: "the way he gets up depends on the direction he moves in during
// it"); the duck stands up its own way, the slide runs out of it only with the run held (else the forward getup).
bool StartRe6Getup(uintptr_t p, uint16_t from) {
    float forward = 0.0f, left = 0.0f;
    Player1MoveDirection(forward, left);
    const bool held = forward != 0.0f || left != 0.0f;
    const char* next = "melee.free_re6_getup";
    if (from == 5 || from == 46) next = "melee.free_re6_crouch_rise";  // the crouch's pose: the rest of the dodge in place
    else if (held && from == 4 && forward > 0.5f && (HeldMaskOf(p) & 0x4000)) next = "melee.free_re6_getup_slide";
    else if (held && forward >= std::fabs(left)) next = "melee.free_re6_getup_forward";
    else if (held && forward <= -0.3f) next = left >= 0.0f ? "melee.free_re6_getup_back_left" : "melee.free_re6_getup_back_right";
    else if (held) next = left > 0.0f ? "melee.free_re6_getup_left" : "melee.free_re6_getup_right";
    for (int k = 0; k < static_cast<int>(std::size(kCombat)); ++k)
        if (std::strcmp(kCombat[k].id, next) == 0) {
            const bool started = StartCombatMove(k, 0, true);
            LOG("re6 evade: %s: %s", next, started ? "started" : "failed");
            return started;
        }
    return false;
}

// RE6's hips and legs on the leg layer, its upper body on the game's three aiming layers (re6_evade.lmt 22.., by the weapon), so the aim moves it.
std::atomic<uint32_t> g_re6Layer7{ 0 }, g_re6Upper[3]{};  // what the SetMotion hook gives the game's own requests, game thread
// "Couteau alternatif : coup de couteau de Leon (RE4)" (user, 2026-11-12: "the knives can change the blow; Sheva's alternative stabs, but
// Chris's alternative has the same blow as the base knives: give it Leon's slash"). The alternative knife 0x0123's blade is armed by the
// game's own slash (weapon_fire 0x1E, layers 0-5 0x51D / 0x51E / 0x51C / 0x540 / 0x541 / 0x53F): its motion's attack window on the
// player (+0x44B bit 0), copied to the knife's +0x1BEC, the blade's shape armed by VA 0xB9E1DA -> 0xC442D0 (traced; recorded: armed at
// its frames 13.7-20.2) - a motion without that window (Leon's) never hits. Leon's three slashes (re4_leon_moves.lmt 2 level, 4 low, 6
// up; 51 frames, his blade's sweep at 9-18) replace the game's on the upper body's three layers (0x51D / 0x51E / 0x51C on layers 0 / 1 / 2:
// the middle, the camera looking up, looking down - user-checked), which the game blends by the camera's pitch: the blow goes where the camera looks,
// in between too (user, 2026-11-12: on the leg layers 3-5 "he trembles, a conflict, and only up, only down or the middle"; first on
// layer 7: "I cannot move any more"). The blade armed by the trainer in Leon's sweep: the knife's flag test (VA 0xB9E182, its +0x1BEC)
// answers "set" for player 1's knife then (KnifeArmStub); the game's own arming, damage and impact follow.
// Also RE4 Remake's primal knife (user, 2026-11-18: "the survival knife with RE4's slash animations, as you did for the BSAA knife"): 0x0128
// while "Haches de RE9 à la place..." holds the knives there (new_weapons.cpp).
std::atomic<bool> g_leonAltSlash{ true };
bool LeonSlashKnife(uint16_t item) { return item == 0x0123 || (item == 0x0128 && !NewWeaponAxes()); }
std::atomic<uintptr_t> g_leonArmedKnife{ 0 };  // the knife unit the game must take as attacking (render thread writes, game thread reads)
std::atomic<uintptr_t> g_re9AxeArmed{ 0 };     // movement.cpp: the axe in RE9's pierce's thrust (its posture), armed as Leon's sweep
void* g_knifeFlagBack = nullptr;               // VA 0xB9E189 (the test's je)

// The reload and the weapon change keep the game's upper body (user, 2026-11-08: "no reload nor swap animation on the ground").
bool Re6UpperBodyIsGames(uintptr_t p) {
    uint32_t action = 0;
    if (!mem::Read(p + 0x10E0, action)) return false;
    if (action >= 0x1F && action <= 0x21) return true;
    // A pump or bolt worked between shots (user, 2026-11-09: "on the ground Chris does not pump the shotgun nor work the S75 between
    // shots"): the fire action 0x1E's own upper body for the Ithaca, the M3, the Jail Breaker, the Hydra and the S75.
    if (action == 0x1E) {
        const uint16_t item = PlayerHeldItem(p);
        if (item == 0x0104 || item == 0x0116 || item == 0x0117 || item == 0x0119 || item == 0x0105) return true;
    }
    // A knife, a grenade, an item: the game's draw, blow, throw or use (their loop only is RE6's pose): the blow waits for the draw's motion to end (user: "the knife does not strike").
    return Re6HeldPoseSlot(p) != 0 && action != 0x1C && action != 0x23 && action > 0x0A;
}

void Re6AimUpperBody(uintptr_t p) {
    const int held = Re6HeldPoseSlot(p);
    const bool slide = g_re6Ground == 3 && g_re6LayeredWhich == 4;
    const bool two = Re6WeaponTwoHanded(p);
    const bool slidePose = slide && !g_re6SlideShot && g_re6SlideFrame < kSlideAimFrom;
    const uint16_t slidePoseSlot = held == 28 ? kRe6SlidePoseKnife : held ? kRe6SlidePoseItem : static_cast<uint16_t>(kRe6SlidePose + (two ? 1 : 0));
    const uint16_t first = slidePose ? slidePoseSlot
                           : held    ? static_cast<uint16_t>(held)
                           : slide   ? (two ? 34 : 31)
                                     : (two ? 25 : 22);
    const bool level = GetTickCount64() < g_re6PitchFrom;  // after the half-turn: the pitch held level, then blended in
    static bool wasLevel = false;
    const bool pitchBack = wasLevel && !level;
    wasLevel = level;
    const bool same = held || slidePose || level;  // one pose on the three layers: no pitch
    uint32_t layers[3] = { MoveMotion(kRe6EvadeBank, first), MoveMotion(kRe6EvadeBank, same ? first : first + 1),
                           MoveMotion(kRe6EvadeBank, same ? first : first + 2) };
    // Two guns (dual_pistols.cpp): RE6's dual poses; a shot from its start, not at the slide's frame (user, 2026-11-13: "firing with the key
    // held at the slide's start makes a burst that takes too many rounds": the shot set again at the slide's frame every tick reached its
    // end at once, and the game's fire, the key held, fired again).
    const int dual = held ? 0 : DualGroundLayers(p, slidePose, slide, level, layers);
    const bool sync = slide && dual != 2;
    for (int k = 0; k < 3; ++k) g_re6Upper[k] = layers[k];
    // The switch out of the slide's pose blended (the aim's start), quicker for a shot; the ground pose after the slide's aim too.
    static uint16_t last = 0;
    float blend = 4.0f;
    if (g_re6GroundEntryBlend > 0.0f) {
        blend = g_re6GroundEntryBlend;
        g_re6GroundEntryBlend = 0.0f;
        LOG("re6 evade: the ground's upper body blended in over %.0f frames", blend);
    }
    if (pitchBack) {
        blend = kPitchBlend;
        LOG("re6 evade: the aim's pitch blended in over %.0f frames", blend);
    }
    if (blend == 4.0f && last != first && Re6SlidePoseSlot(last)) blend = g_re6SlideShot ? 6.0f : kSlideAimBlend;
    else if (blend == 4.0f && last != first && (last == 31 || last == 34) && (first == 22 || first == 25)) blend = kGroundAimBlend;
    if (last != first && blend != 4.0f) LOG("re6 slide: upper body %u -> %u blended over %.0f frames (slide frame %.0f)", last, first, blend, g_re6SlideFrame);
    last = first;
    if (!Re6UpperBodyIsGames(p)) Re6AimLayers(p, layers, sync ? g_re6SlideFrame : 0.0f, sync, blend);
}

// The legs while he is down (user, 2026-11-08): the direction held crawls (re6_evade.lmt 37 forward, 38 back, 39 left, 40 right, moving him by their own root), the body turning with
// the aim plays the pivots (41 / 42, their own turn left out: the aim turns him); 0 = lying still.
int Re6CrawlSlot(uintptr_t p) {
    float forward = 0.0f, left = 0.0f;
    Player1BodyDirection(forward, left);
    if (Re6GroundLegsMirrored()) left = -left;  // mirrored, the left crawl's motion moves him right (as the aim walk's side steps)
    if (std::fabs(forward) > 0.3f || std::fabs(left) > 0.3f) {
        if (std::fabs(forward) >= std::fabs(left)) return forward > 0.0f ? 37 : 38;
        return left > 0.0f ? 39 : 40;
    }
    static float lastYaw = 0.0f;
    static ULONGLONG lastTick = 0, turning = 0;
    static int side = 0;
    const ULONGLONG now = GetTickCount64();
    const float yaw = YawOf(p);
    const float dt = lastTick ? static_cast<float>(now - lastTick) * 0.001f : 0.0f;
    if (dt > 0.0f && dt < 0.2f) {
        const float rate = Wrap(yaw - lastYaw) / dt;
        if (std::fabs(rate) > 0.35f) {
            turning = now;
            side = rate > 0.0f ? 41 : 42;
        }
    }
    if (now != lastTick) {
        lastYaw = yaw;
        lastTick = now;
    }
    if (side && Re6GroundLegsMirrored()) side = side == 41 ? 42 : 41;  // the pivots too
    return side && now - turning < 150 ? side : 0;
}

// The crawl's diagonal (re4r_crouch.lmt 21 forward-left, 22 forward-right, 23 back-left, 24 back-right) for the way held, 0 straight.
int Re6CrawlDiagonal() {
    float forward = 0.0f, left = 0.0f;
    Player1BodyDirection(forward, left);
    if (Re6GroundLegsMirrored()) left = -left;  // mirrored, the forward-left crawl moves him forward-right (as Re6CrawlSlot)
    if (std::fabs(forward) <= 0.3f && std::fabs(left) <= 0.3f) return 0;
    const float angle = std::atan2(left, forward) * 57.2958f;  // 0 forward, 90 left, -90 right, 180 back
    const int sector = static_cast<int>(std::floor((angle + 22.5f) / 45.0f)) & 7;  // 0 F, 1 FL, 2 L, 3 BL, 4 B, 5 BR, 6 R, 7 FR
    static constexpr int kCrawl[8] = { 0, 21, 0, 23, 0, 24, 0, 22 };
    return kCrawl[sector];
}

// On the ground; ducked, only his legs and hips (the game's aim above them).
// The crouch's transition (Re6GroundPose, ducked); true when it set the layer. The WHOLE body plays Leon's descent / rise (user, 2026-11-13:
// "play RE4's upper body during the transition too, then aim again if the key is held"), aim held or not; walking, it is cross-faded into
// the crouched walk (whole body, moving him by its root) over what is left of it. At its end: down, the crouch's legs under the aim again
// (the aim's upper body back) or, the aim let go, the crouched walk; up, the game's whole body.
bool EnterCrouchWalk(uintptr_t p, bool askIdle);  // below

// RE4 remake's crouched walk by the way he goes against his facing, eight ways (user, 2026-11-13: "walking in the diagonals does not
// work"): its index in re4r_crouch.lmt (1 forward, 2 back, 3 left, 4 right, 5 forward-left, 6 back-right, 11 forward-right, 12
// back-left), 0 when no way is held.
int CrouchWalkIndex() {
    float forward = 0.0f, left = 0.0f;
    Player1BodyDirection(forward, left);
    if (Re6GroundLegsMirrored()) left = -left;
    if (std::fabs(forward) <= 0.3f && std::fabs(left) <= 0.3f) return 0;
    const float angle = std::atan2(left, forward) * 57.2958f;  // 0 forward, 90 left, -90 right, 180 back
    const int sector = static_cast<int>(std::floor((angle + 22.5f) / 45.0f)) & 7;  // 0 F, 1 FL, 2 L, 3 BL, 4 B, 5 BR, 6 R, 7 FR
    static constexpr int kWalk[8] = { 1, 5, 3, 12, 2, 6, 4, 11 };
    return kWalk[sector];
}
std::atomic<int> g_crouchWalkShown{ -1 };  // out of the aim: the walk the remap gave last
// Standing: Leon's diagonal walk for the way he goes (13 forward-left, 14 back-right, 15 forward-right, 16 back-left), 0 when straight.
int StandingDiagonalIndex() {
    const int way = CrouchWalkIndex();
    return way == 5 ? 13 : way == 6 ? 14 : way == 11 ? 15 : way == 12 ? 16 : 0;
}
std::atomic<int> g_standingDiagShown{ 0 };
// Steadied (user, 2026-11-17: "the diagonal steps without aiming no longer work, only the native steps" - they had been cut with RE6's
// locomotion, where he turns to his way: the diagonal came while he turned, on and off every frame against the game's walk, the legs
// jumping): a change of the standing diagonal taken once it has held kDiagSettleMs, a diagonal shown kept kDiagHoldMs at least; `reset`
// (not walking) drops it at once.
constexpr ULONGLONG kDiagSettleMs = 120, kDiagHoldMs = 200;
int SteadyStandingDiagonal(int raw, bool reset) {
    static int shown = 0, pending = 0;
    static ULONGLONG pendingSince = 0, shownSince = 0;
    const ULONGLONG now = GetTickCount64();
    if (reset) {
        shown = pending = 0;
        return 0;
    }
    if (raw != pending) {
        pending = raw;
        pendingSince = now;
    }
    if (pending != shown && now - pendingSince >= kDiagSettleMs && (shown == 0 || now - shownSince >= kDiagHoldMs)) {
        shown = pending;
        shownSince = now;
    }
    return shown;
}
// The walk diagonal's motion on the leg layer (TickCrouchWalk), 0 when none: the game's own requests there keep it (Re6GroundMotion; user,
// 2026-11-14: "sometimes a little jump, one frame of the high pose instead of the low one, in the diagonals").
std::atomic<uint32_t> g_diagLayer7{ 0 };
// Getting up with the aim let go (user, 2026-11-13: "it no longer freezes while I hold the aim, but it freezes when I let go"): the game
// walks him again (Re6GroundHoldsPlayer lets his directions through), the legs cross-fading onto the game's own.
std::atomic<bool> g_riseFree{ false };

// The crouch's transitions under the aim (user, 2026-11-13: "remove Leon's descent and rise completely, at least it will be regular; just
// spread the blend between the standing and the crouched pose over a good second"). The layer's +0x24 is no weight (faded, nothing moved,
// then the change came at once: user): the engine's own cross-fade instead (SetMotion's blend), from a clean start - the leg layer first
// put on the body's own motion and frame (layer 0: the very pose shown, no change seen), then on the crouch's legs blended over
// kCrouchBlendFrames (down, 1); getting up (2), the leg layer blended back onto the body's motion over as long, then given back.
constexpr float kCrouchBlendFrames = 60.0f;
constexpr ULONGLONG kCrouchFadeMs = 1000;
// The body's motion and frame (layer 0).
bool BodyMotion(uintptr_t p, uint32_t& motion, float& frame) {
    uint32_t m = 0;
    if (!mem::Read(p + 0x384, m) || !mem::Read(p + 0x398, frame) || !(m & 0xFFFF)) return false;
    motion = m & 0xFFFF;
    return true;
}
// The leg layer on the body's own pose (no blend: nothing seen), so that the next change cross-fades from it.
void LegsOnBody(uintptr_t p, float blend) {
    uint32_t motion = 0;
    float frame = 0.0f;
    if (!BodyMotion(p, motion, frame)) return;
    NextLegBlend(blend > 0.0f ? blend : 0.01f);  // 0 would give the layer's default blend
    LegMirrorFlip(false);
    g_re6Layer7 = motion;
    Re6GroundLegs(p, motion, false, frame);
}
// After the legs were set (Re6GroundPose, ducked); true when the rise is over (the ducked state ended).
bool CrouchFadeWeight(uintptr_t p) {
    if (!g_crouchShift || GetTickCount64() - g_crouchShiftSince < kCrouchFadeMs) return false;
    const int was = g_crouchShift;
    g_crouchShift = 0;
    if (was == 2) {
        g_re6Ground = 0;
        NextLegBlend(20.0f);
        Re6GroundLegsOff(p);
        LOG("crouch walk: up, blended back");
        return true;
    }
    LOG("crouch walk: down, blended in");
    return false;
}

void Re6GroundPose(uintptr_t p) {
    if (g_re6Ground == 2) {
        if (g_crouchShift != 2) g_riseFree = false;  // ducked: his directions held from the game again
        if (g_crouchShift == 2) {  // getting up: the legs cross-fading back to the standing body's (user: "the rise snaps and freezes me")
            if (CrouchFadeWeight(p)) {
                g_riseFree = false;
                return;
            }
            float forward = 0.0f, left = 0.0f;
            Player1BodyDirection(forward, left);
            if (Re6GroundLegsMirrored()) left = -left;
            uint32_t target = 0;
            float frame = 0.0f;
            bool walk = false;
            const bool free = (HeldMaskOf(p) & 0xC00) == 0;  // the aim let go: the game's own legs (its walk moves him)
            g_riseFree = free;
            if (free) {
                if (!BodyMotion(p, target, frame)) return;
            } else if (std::fabs(forward) > 0.3f || std::fabs(left) > 0.3f) {  // RE5's standing walks of the aim (movement.cpp's aim walk), by their root
                target = std::fabs(forward) >= std::fabs(left) ? (forward > 0.0f ? 0x501u : 0x507u) : (left > 0.0f ? 0x50Cu : 0x50Du);
                walk = true;
            } else if (!BodyMotion(p, target, frame)) {
                return;
            }
            if (target != g_re6Layer7.load()) {
                const ULONGLONG left_ms = kCrouchFadeMs - std::min<ULONGLONG>(kCrouchFadeMs, GetTickCount64() - g_crouchShiftSince);
                LegLayerPrime(p);
                NextLegBlend(std::max(8.0f, static_cast<float>(left_ms) * 60.0f / 1000.0f));
                g_re6Layer7 = target;
                Re6GroundLegs(p, target, false, walk ? 0.0f : frame, walk);
            }
            return;
        }
        // Aiming crouched in RE4 remake's crouch (user, 2026-11-13: "aiming crouched I cannot walk any more"): with a direction held, its
        // crouched walks on the legs (forward / back / left / right, the strongest way, as the crawl), moving him by their own root under
        // the game's aim; still, RE6's duck. Also while getting up (the fade out).
        bool walking = false;
        if (g_crouchWalk.load(std::memory_order_relaxed)) {
            float forward = 0.0f, left = 0.0f;
            Player1BodyDirection(forward, left);
            if (Re6GroundLegsMirrored()) left = -left;
            // Eight ways (user, 2026-11-13: "aiming crouched, walking in the diagonals does not work"): the 45-degree sector of the held
            // direction; RE4 remake's list has the forward-left (5) and back-right (6) diagonals, mirrored for forward-right and back-left.
            int walk = -1;
            bool flip = false;
            if (std::fabs(forward) > 0.3f || std::fabs(left) > 0.3f) {
                const float angle = std::atan2(left, forward) * 57.2958f;  // 0 forward, 90 left, -90 right, 180 back
                const int sector = static_cast<int>(std::floor((angle + 22.5f) / 45.0f)) & 7;  // 0 F, 1 FL, 2 L, 3 BL, 4 B, 5 BR, 6 R, 7 FR
                // 11 / 12: the forward-right / back-left walks, the list's own (tools/make_re4r_crouch.py: 5 / 6 mirrored in the file).
                static constexpr int kWalk[8] = { 1, 5, 3, 12, 2, 6, 4, 11 };
                static constexpr bool kFlip[8] = { false, false, false, false, false, false, false, false };
                walk = kWalk[sector];
                flip = kFlip[sector];
            }
            if (walk > 0) {
                if (const uint32_t motion = Re4rCrouchMotion(static_cast<uint16_t>(walk), true)) {
                    g_re6Layer7 = motion;
                    LegMirrorFlip(flip);  // kept while this motion plays (the game's own requests on the layer keep it too)
                    Re6GroundLegs(p, motion, false, 0.0f, true);
                    walking = true;
                }
            }
        }
        if (!walking) {
            LegMirrorFlip(false);
            g_re6Layer7 = MoveMotion(kRe6EvadeBank, 46);
            Re6GroundLegs(p, g_re6Layer7, false);
        }
        CrouchFadeWeight(p);
        return;
    }
    const int crawl = Re6CrawlSlot(p);
    const bool crawling = crawl >= 37 && crawl <= 40;
    // The diagonals (user, 2026-11-14: "lying on the ground I cannot move in the diagonals either, only forward or sideways"): RE6's four
    // crawls blended two by two (re4r_crouch.lmt 21-24, tools/make_re4r_crouch.py), else the strongest way as before.
    const int diagonal = crawling ? Re6CrawlDiagonal() : 0;
    uint32_t legs = diagonal ? Re4rCrouchMotion(static_cast<uint16_t>(diagonal), false) : 0;
    if (!legs) legs = MoveMotion(kRe6EvadeBank, static_cast<uint16_t>(crawl ? crawl : Re6WeaponTwoHanded(p) ? 17 : 16));
    // From one crawl to another (all 56 frames): at the same point of their cycle, blended over 8 frames, not started again.
    static bool wasCrawling = false;
    float start = 0.0f;
    if (crawling && wasCrawling && legs && legs != g_re6Layer7.load()) {
        mem::Read(p + 0x380 + 7 * 0xE0 + 0x18, start);
        if (!(start >= 0.0f && start < 56.0f)) start = 0.0f;
        NextLegBlend(8.0f);
    }
    wasCrawling = crawling;
    g_re6Layer7 = legs;
    Re6GroundLegs(p, legs, false, start, crawling);
    Re6AimUpperBody(p);
}

// The camera goes down and back with him (0..1, camera.cpp's sliders): smoothly, from the dives' start to their getups' start.
void TickRe6Camera(uintptr_t p) {
    static float now = 0.0f;
    static ULONGLONG last = 0;
    const ULONGLONG tick = GetTickCount64();
    const float dt = last ? std::min(static_cast<float>(tick - last) * 0.001f, 0.1f) : 0.0f;
    last = tick;
    float target = 0.0f;
    if (g_re6Ground == 2) target = 0.57f;
    else if (g_re6Ground) target = 1.0f;
    else if (p && PlayerInWeskerMove(p) && g_active.move && g_active.move->bank == kRe6EvadeBank &&
             (g_active.move->index <= 5 || (g_active.move->index >= 43 && g_active.move->index <= 47) || g_active.move->index == kRe6SlideTurn))
        target = g_active.move->index == 5 ? 0.57f : 1.0f;
    const float step = 3.0f * dt;
    now = target > now ? std::min(now + step, target) : std::max(now - step, target);
    SetRe6CameraDrop(now);
}

// Into the crouched walk (the option on, its motions in player 1's lists): the game's idle asked, its motions swapped from there.
bool EnterCrouchWalk(uintptr_t p, bool askIdle = true) {
    if (!p || !g_re4rCrouch.load(std::memory_order_relaxed) || !Re4rCrouchMotion(0, false)) return false;
    g_crouchWalk = true;
    g_crouchBlendUntil = GetTickCount64() + kCrouchBlendMs;
    if (!askIdle) {
        LOG("crouch walk: down, the game's own idle or walk from here");
        return true;
    }
    LOG("crouch walk: down (idle %s)", RequestPlayer(p, 0x00) ? "asked" : "failed");
    return true;
}

// Crouched out of the aim: aiming again puts RE6's duck back under the aim (no descent: he is down), the run stands him up, any other
// action of the game (a hit, a grab, a dodge, a crossing...) ends the crouch there.
void TickCrouchWalk(uintptr_t p) {
    // Out of the aim, walking diagonally (user, 2026-11-13: "only the legs: you put the upper body too, Chris's poses are no longer the
    // native ones"; "he does not go at 45 degrees but nearly sideways" - the game moves him diagonally with its own walk, Leon's motions
    // moved him sideways again): Leon's diagonal on the leg layer only (standing 13-16, crouched 5 / 6 / 11 / 12), no root of its own,
    // the game's walk (or the crouched walk's whole body) moving him and keeping the rest.
    {
        static bool diagLegs = false;
        int legs = 0;
        uint32_t act = 0;
        const bool crouched = g_crouchWalk.load(std::memory_order_relaxed);
        // Standing, steadied (SteadyStandingDiagonal: with RE6's locomotion he faces his way, the diagonal coming while he turns - it went
        // on and off every frame, the legs jumping, and was cut there for a while).
        const bool walking = p && !g_re6Ground && (crouched || g_walkDiagonals.load(std::memory_order_relaxed)) &&
                             mem::Read(p + 0x10E0, act) && act >= 0x02 && act <= 0x06 && !Player1Sprinting();
        if (walking && crouched) {
            const int way = CrouchWalkIndex();
            if (way == 5 || way == 6 || way == 11 || way == 12) legs = way;
        }
        legs = walking && !crouched ? SteadyStandingDiagonal(StandingDiagonalIndex(), false) : (SteadyStandingDiagonal(0, true), legs);
        // Standing with the handgun's low ready (user: "no way to keep the low pose?"): the diagonal with its upper body baked in (17-20),
        // on the whole body (the low ready's overlay and the legs both want this layer).
        const bool lowReady = legs >= 13 && legs <= 16 && LowReadyPoseWanted(p);
        if (lowReady) legs += 4;
        const uint32_t motion = legs ? Re4rCrouchMotion(static_cast<uint16_t>(legs), false) : 0;
        g_diagLayer7 = motion;
        if (motion) {
            if (!diagLegs) NextLegBlend(8.0f);
            LegMirrorFlip(false);
            Re6GroundLegs(p, motion, lowReady, 0.0f, false);
            diagLegs = true;
        } else if (diagLegs) {
            diagLegs = false;
            // Back to the low ready straight from the diagonal (its upper body is the low ready's), not through the game's own pose of the
            // layer first (the high ready for a frame: user, 2026-11-14).
            if (p && !g_re6Ground && !(LowReadyPoseWanted(p) && Re6GroundLegsToLowReady(p))) {
                NextLegBlend(8.0f);
                Re6GroundLegsOff(p);
            }
        }
    }
    if (!g_crouchWalk.load(std::memory_order_relaxed) || g_re6Ground) return;
    uint32_t action = 0;
    if (!p || !g_re4rCrouch.load(std::memory_order_relaxed) || !mem::Read(p + 0x10E0, action)) {
        g_crouchWalk = false;
        return;
    }
    const bool keyHeld = (HeldMaskOf(p) & 0xC00) != 0;
    const bool aiming = (action >= 0x1B && action <= 0x1E) || (action >= 0x22 && action <= 0x27);
    // A reload too (user, 2026-11-13: "the reloads play standing, the legs do not stay crouched"): the crouch's legs under the game's
    // action, the crouched walk again after it (the ducked state's own exit).
    // Healing too (0x5F / 0x60, the spray's or a herb's; user, 2026-11-13: "healing plays standing and stands Chris up").
    const bool reloading = (action >= 0x1F && action <= 0x21) || action == 0x5F || action == 0x60;
    if ((keyHeld && aiming) || reloading) {
        g_re6Ground = 2;
        g_re6GroundFrom = 46;
        g_re6GroundSince = GetTickCount64();
        Re6GroundPose(p);
        LOG("crouch walk: aiming, RE6's duck under the aim (action %X)", action);
        return;
    }
    // The run action is also RE6's locomotion's walk (user, 2026-11-13: "again he stands up by himself": action 5 while walking): only the
    // sprint (the run key held) stands him up.
    if ((action == 0x05 && Player1Sprinting()) || (action > 0x0A && !(action >= 0x1B && action <= 0x21) && !reloading)) {
        g_crouchWalk = false;
        LOG("crouch walk: left for the game's action %X", action);
    }
}

bool Re6EvadeEnded(uintptr_t p, const CombatMove& move) {
    // RE4 remake's crouch down: down for good - under the aim RE6's duck (the crouch walk when it is let go), else the crouch walk.
    if (std::strcmp(move.id, "melee.free_re4r_crouch_down") == 0) {
        if (HeldMaskOf(p) & 0xC00) {
            g_crouchWalk = true;
            g_re6Ground = 2;
            g_re6GroundFrom = 46;
            g_re6GroundSince = GetTickCount64();
            Re6GroundPose(p);
            LOG("crouch walk: down, aiming (idle %s)", RequestPlayer(p, 0x00) ? "asked" : "failed");
            return true;
        }
        if (EnterCrouchWalk(p)) return true;
        return false;
    }
    // The dodge in place stands up again by itself, aim held or not (user, 2026-11-09: as in RE6), the back dash ends standing; the crouch's
    // descent and the ground rolls end down.
    const bool crouch = &move == &kCombat[kRe6CrouchMove];
    const bool roll = move.index == 43 || move.index == 44 || move.index == 47;  // the rolls and the back dash, on the ground
    const bool turn = move.index == kRe6SlideTurn;  // the slide's half-turn: as the slide's end
    if (move.bank != kRe6EvadeBank || (!crouch && !roll && !turn && move.index > 4)) return false;
    const uint16_t from = crouch ? 46 : turn ? 4 : move.index;
    if (turn) {
        // Facing back now: the aim's yaw with him (else the aim would pivot him back to the camera's way at once).
        const float yaw = YawOf(p);
        LOG("re6 slide: half-turn over, facing %.2f (%.2f at its start)", yaw, g_re6TurnStartYaw);
        mem::Write(p + 0x2A10, yaw);
        mem::Write(p + 0x1024, yaw);
    }
    if (!(HeldMaskOf(p) & 0xC00)) {
        if (crouch && EnterCrouchWalk(p)) return true;
        return StartRe6Getup(p, from);
    }
    g_re6Ground = crouch ? 2 : 1;
    g_re6GroundFrom = from;
    if (turn) {
        g_re6GroundEntryBlend = kTurnAimBlend;
        g_re6PitchFrom = GetTickCount64() + kLevelMs;
    }
    g_re6GroundSince = GetTickCount64();
    Re6GroundPose(p);
    LOG("re6 evade: stays down aiming after %s (idle %s)", move.name, RequestPlayer(p, 0x00) ? "asked" : "failed");
    return true;
}

// A whole-body dive with the aim not held: up at its landing.
void TickRe6DiveLanding(uintptr_t p) {
    if (!p || g_re6Ground || !PlayerInWeskerMove(p) || !g_active.move || g_active.move->bank != kRe6EvadeBank || g_active.move->index > 3 ||
        (HeldMaskOf(p) & 0xC00))
        return;
    uint32_t motion = 0;
    float frame = 0.0f;
    if (!mem::Read(p + 0x384, motion) || (motion & 0xFFFF) != (MoveMotion(kRe6EvadeBank, g_active.move->index) & 0xFFFF) ||
        !mem::Read(p + 0x398, frame) || frame < kRe6DiveLanding[g_active.move->index])
        return;
    LOG("re6 evade: %s landed at frame %.0f, the aim not held: up at once", g_active.move->name, frame);
    StartRe6Getup(p, g_active.move->index);
}

bool Fresh(std::atomic<DWORD>& asked) {
    const DWORD tick = asked.exchange(0);
    return tick && static_cast<int32_t>(GetTickCount() - tick) < 300;
}

bool StartCombatMoveById(const char* id, bool faster = false) {
    const int k = CombatIndex(id);
    if (k < 0 || !StartCombatMove(k, 0, true)) return false;
    if (faster) {
        g_re6Sped = &kCombat[k];
        g_re6SpedSince = GetTickCount();
    }
    return true;
}

// The knife repair's sharpening: the knife turned over in his hand as Leon turns his axe to look at it (user, 2026-11-17: "at the end of
// the sharpening Leon looks at his axe and turns the object in his hand; in RE5 you do not turn the knife, so the end is a little odd").
// RE9's 1141_Sharpen: the axe's turn about its handle relative to his right hand (R_Wep in R_Arm_Hand, signed, every 4 frames; the
// motion is the trainer's 1:1, 544 frames): 0 until 252, 208 degrees from 280 to 388, back by 424. Applied to the knife's joints round
// its own long axis (its joint 0's z: RE5's knife model runs along it, box z -11..55) at its grip, after the game built the joints
// (camera.cpp's view copy cave, game thread: SharpenKnifeFrame); the joints far from the grip (its sheath's) left.
constexpr struct { float frame, degrees; } kSharpenTurn[] = {
    { 252.0f, 0.0f },   { 256.0f, 23.2f },  { 260.0f, 65.5f },  { 264.0f, 107.0f }, { 268.0f, 145.8f }, { 272.0f, 180.2f },
    { 276.0f, 204.3f }, { 280.0f, 207.8f }, { 388.0f, 207.8f }, { 392.0f, 206.0f }, { 396.0f, 188.5f }, { 400.0f, 158.9f },
    { 404.0f, 122.5f }, { 408.0f, 83.8f },  { 412.0f, 47.2f },  { 416.0f, 17.9f },  { 420.0f, 1.5f },   { 424.0f, 0.0f } };
constexpr float kSharpenPalmRise = 5.0f;     // cm over the left palm the blade is aimed at (SharpenKnifeFrame)
std::atomic<uintptr_t> g_sharpenPlayer{ 0 };  // render thread -> game thread: player 1 while the sharpening plays
std::atomic<uint32_t> g_sharpenMotion{ 0 };   // its layer 0 motion (& 0xFFFF)
bool g_sharpenCave = false;                   // render thread: the view copy cave held for it

float SharpenTurnAt(float frame) {
    if (frame <= kSharpenTurn[0].frame || frame >= kSharpenTurn[std::size(kSharpenTurn) - 1].frame) return 0.0f;
    for (size_t i = 1; i < std::size(kSharpenTurn); ++i)
        if (frame <= kSharpenTurn[i].frame) {
            const auto& a = kSharpenTurn[i - 1];
            const auto& b = kSharpenTurn[i];
            return a.degrees + (b.degrees - a.degrees) * (frame - a.frame) / (b.frame - a.frame);
        }
    return 0.0f;
}

void TickSharpenTurn(uintptr_t p) {  // render thread, every frame
    const bool on = p && g_active.move && g_active.move == &kCombat[kKnifeRepairMove] && PlayerInWeskerMove(p);
    if (on && !g_sharpenCave) g_sharpenCave = UseCameraCopyCave(true);
    g_sharpenMotion = on ? (MoveMotion(kCombat[kKnifeRepairMove].bank, kCombat[kKnifeRepairMove].index) & 0xFFFF) : 0;
    g_sharpenPlayer = on ? p : 0;
    if (!on && g_sharpenCave) {
        UseCameraCopyCave(false);
        g_sharpenCave = false;
    }
}

// RE3 remake's dodges played faster too (user, 2026-11-13: "speed RE3's animations up a little, the steps and the perfect dodges, to 1.2":
// the perfect roll outlasted the aim window of the slow motion); perfect_dodge.cpp waits for their end before its aim window starts.
constexpr float kRe3DodgeSpeed = 1.2f;
std::atomic<bool> g_re3DodgePlaying{ false };

// RE9's running kick played slower (user, 2026-11-29: "the running kick works but it looks sped up, slow it down a little").
constexpr float kRe9DashKickSpeed = 0.8f;

void TickRe6GroundSpeed(uintptr_t p) {
    const bool re3 = p && g_active.move && g_active.move->bank == kRe3DodgeBank && PlayerInWeskerMove(p);
    g_re3DodgePlaying = re3;
    const bool dashKick = p && g_active.move && std::strcmp(g_active.move->id, "melee.free_re9_dash_kick") == 0 && PlayerInWeskerMove(p);
    const bool playing = p && ((g_re6Sped && PlayerInWeskerMove(p) && g_active.move == g_re6Sped) || re3 || dashKick);
    if (!playing) {
        if (g_re6SpedPlayer) mem::Write(g_re6SpedPlayer + 0xFD4, g_re6SpedScale);
        g_re6SpedPlayer = 0;
        if (g_re6Sped && GetTickCount() - g_re6SpedSince > 300) g_re6Sped = nullptr;  // past its start: over
        return;
    }
    if (g_re6SpedPlayer != p) {
        float scale = 1.0f;
        if (!mem::Read(p + 0xFD4, scale) || scale < 0.5f || scale > 2.0f) return;  // not the plain 1.0 expected
        g_re6SpedPlayer = p;
        g_re6SpedScale = scale;
    }
    mem::Write(p + 0xFD4, g_re6SpedScale * (re3 ? kRe3DodgeSpeed : dashKick ? kRe9DashKickSpeed : kRe6GroundSpeed));
}

// "Au sol : roulade ou dash arrière (RE6)": lying, left / right held rolls that way, back the back dash on the ground, forward the getup forward
// then the forward dive, none the back roll that stands him up.
// "Se baisser en visant": while he aims standing, down in the frozen low pose; pressed again (or the aim let go), up.
void TickRe6Shortcuts(uintptr_t p) {
    if (!p) return;
    if (Fresh(g_re6GroundMoveAsked)) {
        if (g_re6Ground != 1) {
            LOG("re6 ground move: not lying (ground %d)", g_re6Ground);
        } else if (!StaminaAllowsRe6Dodge()) {
            LOG("re6 ground move: refused, the stamina's red arc (strict)");
        } else {
            float forward = 0.0f, left = 0.0f;
            Player1MoveDirection(forward, left);
            const bool side = std::fabs(left) >= 0.3f && std::fabs(left) > std::fabs(forward);
            const bool along = std::fabs(forward) >= 0.3f && !side;
            const char* id = side                    ? (left > 0.0f ? "melee.free_re6_ground_roll_left" : "melee.free_re6_ground_roll_right")
                             : along && forward < 0.0f ? "melee.free_re6_ground_back_dash"
                             : along                  ? "melee.free_re6_getup_forward"
                                                      : "melee.free_re6_ground_back_roll";
            g_re6ForwardDash = along && forward > 0.0f;
            g_re6ForwardDashSince = GetTickCount();
            g_re6Ground = 0;
            Re6GroundLegsOff(p);
            const bool started = StartCombatMoveById(id, std::strcmp(id, "melee.free_re6_ground_back_roll") != 0);
            if (started) StaminaSpendDodge(DodgeCostOf(g_re6ForwardDash ? "melee.free_re6_dodge_forward" : id));  // the forward dash: its dive's
            LOG("re6 ground move: %s %s", id, started ? "started" : "failed");
        }
    }
    if (g_re6ForwardDash) {  // the getup forward nearly done: the dive
        uint32_t motion = 0;
        float frame = 0.0f;
        const int getup = CombatIndex("melee.free_re6_getup_forward");
        const bool settling = GetTickCount() - g_re6ForwardDashSince < 300;
        if (!PlayerInWeskerMove(p) || !g_active.move || g_active.move != &kCombat[getup]) {
            if (!settling) g_re6ForwardDash = false;
        } else if (mem::Read(p + 0x384, motion) && (motion & 0xFFFF) == (MoveMotion(kRe6EvadeBank, g_active.move->index) & 0xFFFF) &&
                   mem::Read(p + 0x398, frame) && frame >= kDashDiveFrom) {
            g_re6ForwardDash = false;
            LOG("re6 ground move: forward dash, the dive from the getup's frame %.0f %s", frame,
                StartCombatMoveById("melee.free_re6_dodge_forward", true) ? "started" : "failed");
        }
    }
    if (Fresh(g_re6CrouchAsked)) {
        uint32_t action = 0;
        mem::Read(p + 0x10E0, action);
        // RE4 remake's crouch: no move in place either way (user, 2026-11-13: "you forced an animation in place for the crouch's transitions,
        // in RE4 you walk while crouching or standing up; here I am very vulnerable in a fight"): the legs blend into or out of the crouch
        // under the aim, and he walks on.
        if (g_re6Ground == 2 && g_crouchWalk.load()) {
            g_crouchWalk = false;
            g_crouchShift = 2;  // the legs cross-faded back onto the standing body's (Re6GroundPose, primed), ducked until then
            g_crouchShiftSince = GetTickCount64();
            Re6GroundPose(p);
            LOG("crouch walk: getting up under the aim");
        } else if (g_re6Ground == 2 && g_crouchShift != 2) {
            g_re6Ground = 0;
            Re6GroundLegsOff(p);
            LOG("re6 crouch: up %s", StartRe6Getup(p, 46) ? "started" : "failed");
        } else if (!g_re6Ground && action >= 0x1B && action <= 0x1E && !PlayerInWeskerMove(p)) {
            const bool re4 = g_re4rCrouch.load() && Re4rCrouchMotion(0, false);  // its list put in place now if it was not
            if (re4) {
                g_crouchWalk = true;
                g_re6Ground = 2;
                g_re6GroundFrom = 46;
                g_re6GroundSince = GetTickCount64();
                g_crouchShift = 1;  // the crouch's legs cross-faded in from the body's own pose (CrouchFadeWeight)
                g_crouchShiftSince = g_re6GroundSince;
                LegsOnBody(p, 0.0f);
                NextLegBlend(kCrouchBlendFrames);
                Re6GroundPose(p);
                LOG("crouch walk: down under the aim (action %X), faded in", action);
            } else {
                LOG("re6 crouch: down (RE6's) %s", StartCombatMove(kRe6CrouchMove) ? "started" : "failed");
            }
        } else {
            LOG("re6 crouch: refused (ground %d, action %X)", g_re6Ground, action);
        }
    }
}

// RE6's half-turn in the slide (user, 2026-11-09: "the half-turn when I go backwards during the slide"; recorded in RE6: the slide cut at its
// frame ~39 for BhB 2C, its root turning 180 degrees in 30 frames as it slides on, lying facing back at its end): backwards held during either
// slide (under the aim or whole-body), from its frame kTurnFrom to kTurnTo, plays it, then down aiming or up as at a slide's end (Re6EvadeEnded).
constexpr float kTurnFrom = 10.0f, kTurnTo = 70.0f;
void TickRe6SlideTurn(uintptr_t p) {
    if (!p) return;
    float frame = -1.0f;
    const bool layered = g_re6Ground == 3 && g_re6LayeredWhich == 4;
    if (layered) {
        frame = g_re6SlideFrame;
    } else if (!g_re6Ground && PlayerInWeskerMove(p) && g_active.move && g_active.move->bank == kRe6EvadeBank && g_active.move->index == 4) {
        uint32_t motion = 0;
        if (mem::Read(p + 0x384, motion) && (motion & 0xFFFF) == g_active.motion) mem::Read(p + 0x398, frame);
    }
    if (frame < kTurnFrom || frame > kTurnTo) return;
    float forward = 0.0f, left = 0.0f;
    Player1BodyDirection(forward, left);
    if (forward > -0.5f) return;
    if (layered) {
        g_re6Ground = 0;
        Re6GroundLegsOff(p);
    }
    g_re6TurnStartYaw = YawOf(p);
    LOG("re6 slide: backwards at its frame %.0f, the half-turn %s", frame, StartCombatMove(kRe6SlideTurnMove, 0, true) ? "started" : "failed");
}

// An item the game does not aim, lying down (user, 2026-11-10: "Chris does not pivot to follow the camera on the ground in the third person with an
// ammunition box"): the game's idle camera turns about him; his body turned towards the camera's yaw (P+0x2A10) as the aim does, at most
// kGroundTurnRate radians a second (the ground's pivots play from his turning, Re6CrawlSlot).
constexpr float kGroundTurnRate = 4.0f;
void Re6TurnWithCamera(uintptr_t p) {
    static ULONGLONG last = 0;
    const ULONGLONG now = GetTickCount64();
    const float dt = last && now - last < 200 ? static_cast<float>(now - last) * 0.001f : 0.0f;
    last = now;
    float camera = 0.0f;
    if (!mem::Read(p + 0x2A10, camera)) return;
    const float body = YawOf(p), diff = Wrap(camera - body), step = kGroundTurnRate * dt;
    if (std::fabs(diff) < 1e-3f) return;
    const float yaw = std::fabs(diff) <= step ? camera : Wrap(body + (diff > 0.0f ? step : -step));
    mem::Write(p + 0x1024, yaw);
    const float quat[4] = { 0.0f, std::sin(yaw * 0.5f), 0.0f, std::cos(yaw * 0.5f) };
    mem::SafeWrite(reinterpret_cast<void*>(p + 0x40), quat, sizeof(quat));
}

void TickRe6Ground() {
    // action_log.cpp's prompt hooks hide player 1's melee prompts while he lies on RE6's ground (Re6LyingDown).
    static bool promptHooks = false;
    if (!promptHooks && (g_re6Ground == 1 || g_re6Ground == 3)) promptHooks = EnsurePromptPressHook();
    const uintptr_t p1 = actors::InGame() ? actors::Player(0) : 0;
    TickRe6Shortcuts(p1);
    TickRe6GroundSpeed(p1);
    TickSharpenTurn(p1);
    TickRe6DiveLanding(p1);
    TickRe6SlideTurn(p1);
    TickCrouchWalk(p1);
    if (!g_re6Ground) return;
    const uintptr_t p = actors::InGame() ? actors::Player(0) : 0;
    uint32_t action = 0;
    if (!p || !mem::Read(p + 0x10E0, action)) {
        g_re6Ground = 0;
        return;
    }
    // Healing too (0x5F / 0x60, the spray's or a herb's; user, 2026-11-13: "healing plays standing and stands Chris up").
    const bool reloading = (action >= 0x1F && action <= 0x21) || action == 0x5F || action == 0x60;
    const bool aiming = (action >= 0x1B && action <= 0x1E) || (action >= 0x22 && action <= 0x27) || reloading;
    const bool waiting = action == 0 && GetTickCount64() - g_re6GroundSince < 500;
    const bool keyHeld = (HeldMaskOf(p) & 0xC00) != 0;
    if (g_re6Ground == 3) {
        // RE6's slide with the aim held (user, 2026-11-08: "if the aim is held he aims during the slide, not just at its end"):
        // its legs and hips on the leg layer under the game's aim, moving him by their own root; the aim released,
        // the whole-body slide from the same frame (a tap gives that one from the start).
        const uint16_t slideSlot = g_re6LayeredWhich == 4 ? (Re6WeaponTwoHanded(p) ? 19 : 18) : static_cast<uint16_t>(g_re6LayeredWhich);
        const uint32_t motion = MoveMotion(kRe6EvadeBank, slideSlot);
        const uintptr_t record = p + 0x380 + 7 * 0xE0;
        float frame = 0.0f;
        uint16_t current = 0;
        mem::Read(record + 0x18, frame);
        mem::Read(record + 4, current);
        const bool playing = current == motion;
        if (playing && frame > g_re6SlideFrame) g_re6SlideFrame = frame;
        if (!keyHeld) {
            g_re6Ground = 0;
            Re6GroundLegsOff(p);
            // Down already: up at once (user, 2026-11-08: "as soon as I let go of the aim, the getup; there is a dead time on the ground"). A tap at its very start stays the whole slide.
            if ((g_re6LayeredWhich == 4 && g_re6SlideFrame >= 30.0f) ||
                (g_re6LayeredWhich < 4 && g_re6SlideFrame >= kRe6DiveLanding[g_re6LayeredWhich])) {
                StartRe6Getup(p, static_cast<uint16_t>(g_re6LayeredWhich));
                return;
            }
            for (int k = 0; k < static_cast<int>(std::size(kCombat)); ++k)
                if (std::strcmp(kCombat[k].id, kRe6Layered[g_re6LayeredWhich].move) == 0) {
                    g_moveBeginOverride = g_re6SlideFrame;
                    LOG("re6 slide: aim released at frame %.0f, whole body %s", frame, StartCombatMove(k, 0, true) ? "started" : "failed");
                    g_moveBeginOverride = -1.0f;
                }
            return;
        }
        if ((GetTickCount64() - g_re6GroundSince > 400 && !aiming) || action == 0x2C || action == 0x2A) {  // RE6's slide down a ledge (Re6SlideDownTick)
            LOG("re6 slide: stopped (action %X)", action);
            g_re6Ground = 0;
            Re6GroundLegsOff(p);
            return;
        }
        g_re6Layer7 = motion;
        if (g_re6LayeredWhich == 4 && action == 0x1E && !g_re6SlideShot) {
            g_re6SlideShot = true;
            LOG("re6 slide: a shot at frame %.0f, the slide's aim from here", g_re6SlideFrame);
        }
        Re6GroundLegs(p, motion, false, g_re6SlideFrame, true);  // the game moves him by its root: the same distance as the whole-body slide, and its collisions
        Re6AimUpperBody(p);
        if (playing && frame >= kRe6Layered[g_re6LayeredWhich].frames * 0.97f) {
            g_re6Ground = 1;
            g_re6GroundFrom = static_cast<uint16_t>(g_re6LayeredWhich);
            g_re6GroundSince = GetTickCount64();
        }
        return;
    }
    // A crouch's transition plays to its end whatever the aim does (CrouchShiftLegs decides then); a hit or a grab still ends it.
    if (g_re6Ground == 2 && g_crouchShift == 2 && (action <= 0x0A || aiming)) {
        Re6GroundPose(p);
        return;
    }
    // The aim let go while he runs off (user: "no getup, he teleports up"): the game is already in its walk or run, actions up to 0xA.
    const bool unaimable = keyHeld && action <= 0xA && Re6HeldPoseSlot(p) != 0;  // an item the game does not aim: still down
    if (!aiming && !waiting && !unaimable && !(action <= 0xA && !keyHeld)) {  // a hit, a grab, another dodge...: the game's from here
        LOG("re6 evade: up without a getup (action %X)", action);
        g_re6Ground = 0;
        Re6GroundLegsOff(p);
        return;
    }
    if (!keyHeld && !reloading) {
        const uint16_t from = g_re6GroundFrom;
        const bool ducked = g_re6Ground == 2;
        const int shift = g_crouchShift;
        g_crouchShift = 0;
        g_re6Ground = 0;
        Re6GroundLegsOff(p);
        if (ducked && shift == 2) return;  // getting up: up
        if (ducked && EnterCrouchWalk(p, false)) return;  // RE4 remake's crouch from here, his walk not stopped
        StartRe6Getup(p, from);
        return;
    }
    if (unaimable) Re6TurnWithCamera(p);
    Re6GroundPose(p);
}

// The slide playing (its whole-body move or, under the aim, its legs on layer 7: TickRe6Ground's state 3): from its window's start the grunt,
// then each enemy its legs reach (LimbContact on the shins and feet; the zone in front for one without hurt shapes) hit once per slide.
constexpr float kSlideHitFrom = 6.0f, kSlideHitTo = 60.0f;  // frames of RE6's slide (BhA C8, 109): from the drop to the getup's point

// The slide breaks the crates (user, 2026-11-09). A wooden crate (uOm0890, vtable RVA 0xBC1E68) is a unit as the enemies: health int16 +0x1364 (1),
// action +0x10E0 (0, broken 1), the attacker's pad +0x136C, position +0x30 (its base). Its OnHit (vtable +0x104, VA 0xA943B0, ret 0x14; the
// hit dispatcher calls it at VA 0x77A084) while whole (byte +0x19E0 clear): a player attacker's pad to +0x136C (not one whose +0x2DA8 is 2),
// its hit shape's collision call (VA 0xD3DAF0), its break action Request(1, 1, 0, -1, 0) (+0xDC = the request core VA 0xB59030, the
// enemies'), SetHealth(0) (+0x10C, VA 0x84F740) and VA 0x791FF0(crate, 7, 0) on [0x1249C1C] (a manager that only acts with its session flag
// set: the online sync). Traced and read live 2026-11-09 (one knife slash broke it; its break action's setup writes the health again).
// The trainer does the same without the collision call for every level object (sObjModel) whose OnHit is that one, whole and alive, a
// shin or foot of Chris within 55 cm of its axis and up to 1 m above its base.
constexpr uintptr_t kCrateOnHit = 0x6943B0;  // RVA
constexpr float kCrateRadius = 55.0f, kCrateHeight = 100.0f;

bool BreakCrate(uintptr_t p, uintptr_t crate) {
    uint8_t pad = 0;
    if (mem::Read(p + 0x2D9C, pad)) mem::Write<int32_t>(crate + 0x136C, pad);
    if (!RequestEnemy(crate, 1)) return false;
    uintptr_t vtable = 0, setHealth = 0, manager = 0;
    __try {
        if (mem::Read(crate, vtable) && mem::Read(vtable + 0x10C, setHealth) && setHealth)
            reinterpret_cast<void(__fastcall*)(void*, void*, int)>(setHealth)(reinterpret_cast<void*>(crate), nullptr, 0);
        if (mem::Read(reinterpret_cast<uintptr_t>(mem::Rva(0xE49C1C)), manager) && manager)
            reinterpret_cast<void(__fastcall*)(void*, void*, uintptr_t, int, int)>(mem::Rva(0x391FF0))(reinterpret_cast<void*>(manager),
                                                                                                   nullptr, crate, 7, 0);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    return true;
}

void SlideBreakCrates(uintptr_t p, const LimbPoints& limbs, const float* pos, uint32_t parts = 0xF0) {
    uintptr_t om = 0, array = 0;
    uint32_t count = 0;
    if (!mem::Read(reinterpret_cast<uintptr_t>(mem::Rva(0xDB2720)), om) || !om || !mem::Read(om + 0x24, count) ||
        !mem::Read(om + 0x30, array) || !array || count > 4096)
        return;
    const uintptr_t onHit = reinterpret_cast<uintptr_t>(mem::Rva(kCrateOnHit));
    for (uint32_t i = 0; i < count; ++i) {
        uintptr_t o = 0, vtable = 0, fn = 0;
        float at[3]{};
        if (!mem::Read(array + 4 * i, o) || !o || !mem::SafeRead(reinterpret_cast<void*>(o + 0x30), at, sizeof(at))) continue;
        const float dx = at[0] - pos[0], dz = at[2] - pos[2];
        if (dx * dx + dz * dz > 300.0f * 300.0f || !mem::Read(o, vtable) || !mem::Read(vtable + 0x104, fn) || fn != onHit) continue;
        uint8_t broken = 1;
        int16_t health = 0;
        if (!mem::Read(o + 0x19E0, broken) || broken || !mem::Read(o + 0x1364, health) || health <= 0) continue;
        bool touched = false;
        for (size_t k = 0; k < std::size(kLimbParts) && !touched; ++k) {  // the parts asked (the slide: shins and feet)
            if (!limbs.ok[k] || !(parts & (1u << k))) continue;
            for (int s = 0; s <= 4 && !touched; ++s) {
                const float t = s / 4.0f;
                float point[3];
                for (int c = 0; c < 3; ++c) point[c] = limbs.a[k][c] + (limbs.b[k][c] - limbs.a[k][c]) * t;
                const float px = point[0] - at[0], pz = point[2] - at[2];
                touched = px * px + pz * pz <= kCrateRadius * kCrateRadius && point[1] >= at[1] - 20.0f &&
                          point[1] <= at[1] + kCrateHeight;
            }
        }
        if (!touched) continue;
        const bool broke = BreakCrate(p, o);
        LOG("re6 slide: crate %s %08X %s", UnitClassName(o), static_cast<unsigned>(o), broke ? "broken" : "refused");
    }
}

void TickSlideBlow(uintptr_t p) {
    float frame = -1.0f;
    if (p && g_re6Ground == 3 && g_re6LayeredWhich == 4) {
        frame = g_re6SlideFrame;
    } else if (p && g_active.move && g_active.move->bank == kRe6EvadeBank && g_active.move->index == 4 && PlayerInWeskerMove(p)) {
        uint32_t motion = 0;
        if (mem::Read(p + 0x384, motion) && (motion & 0xFFFF) == g_active.motion) mem::Read(p + 0x398, frame);
    }
    if (frame < 0.0f) return;
    const ULONGLONG now = GetTickCount64();
    if (now - g_slideBlow.seen > 250) g_slideBlow = {};  // a new slide (the aim's switch between its two forms keeps the same one)
    g_slideBlow.seen = now;
    if (frame < kSlideHitFrom || frame > kSlideHitTo) return;
    if (!g_slideBlow.swung) {
        g_slideBlow.swung = true;
        PlayMoveGrunt(p);
    }
    float pos[3]{};
    if (!mem::SafeRead(reinterpret_cast<void*>(p + 0x30), pos, sizeof(pos))) return;
    const float facing = YawOf(p);
    const LimbPoints limbs = ReadLimbs(p);
    for (uintptr_t e : actors::Enemies()) {
        bool done = false;
        for (int k = 0; k < g_slideBlow.hits; ++k) done = done || g_slideBlow.hit[k] == e;
        float ep[3]{};
        int16_t health = 0;
        if (done || g_slideBlow.hits >= 16 || !mem::Read(e + 0x1364, health) || health <= 0 ||
            !mem::SafeRead(reinterpret_cast<void*>(e + 0x30), ep, sizeof(ep)))
            continue;
        const float dx = ep[0] - pos[0], dz = ep[2] - pos[2];
        if (dx * dx + dz * dz > 600.0f * 600.0f) continue;
        bool zone = false;
        const char* limb = LimbContact(limbs, e, zone, 0xF0);  // shins and feet
        if (zone) {
            if (dx * dx + dz * dz > 120.0f * 120.0f || std::fabs(ep[1] - pos[1]) > kHeight ||
                std::fabs(Wrap(std::atan2(dx, dz) - facing)) > kArc)
                continue;
        } else if (!limb) {
            continue;
        }
        LOG("re6 slide: %s on %08X at frame %.0f", limb ? limb : "no hurt shape: the zone", static_cast<unsigned>(e), frame);
        g_slideBlow.hit[g_slideBlow.hits++] = e;
        if (g_slideBlow.hits == 1) PlayMoveImpact(kSlideBlow, e);
        Strike(p, e, kSlideBlow);
    }
    SlideBreakCrates(p, limbs, pos);
}

// ---- The RE6 melee (user, 2026-11-09: "the attack key: a first blow (a hit received, no prompt); pressed again, the second, stronger,
// that opens a chosen prompt ... each character his own two-blow combo, an option in each character's free melee tab; attack with
// the direction back: the back elbow; sprint + attack: the shoulder charge ...; before the quick shot or shooting without aiming when
// an enemy is near, after them otherwise"). Per character (Player1CharacterIndex, swaps.cpp's tab choices): the combo (0 none: the
// attack key does what it did), the sprint attack (shoulder / jump kick / variant / random), the elbow (n° 30 / 31 / random). An enemy
// within kRe6MeleeReach (kRe6SprintReach sprinting): sprinting the sprint attack, the direction back the elbow, without stamina the
// tired blow, a two-handed weapon its generic combo, else the character's combo; no enemy but a whole crate in front: the crate blow
// (high above his feet or on the ground). The press is taken a frame later (the RE6 parry on the same key goes first). The second blow:
// pressed during the first, it starts at the first's window end + 4 frames; pressed within 0.5 s after the first, at once.
constexpr float kRe6MeleeReach = 250.0f, kRe6SprintReach = 400.0f, kRe6CrateReach = 160.0f;
// Per settings row (settings_rows.hpp: the game's characters, then the imported ones).
std::atomic<int> g_re6ComboOf[kMaxSettingsRows]{}, g_re6SprintOf[kMaxSettingsRows]{}, g_re6ElbowOf[kMaxSettingsRows]{};
// "Aléatoire" check boxes (user, 2026-11-09: "I see no box to tick for the random"): every variant drawn at each blow.
std::atomic<bool> g_re6SprintRandom[kMaxSettingsRows]{}, g_re6ElbowRandom[kMaxSettingsRows]{};
// The finisher (user, 2026-11-09: "the finisher, a choice too, is played by attacking an enemy already staggered"): per character, 0 the
// combo's own (its RE6 character's), 1 the game's Finisher Front, 2.. the RE6 finishers of kRe6Finishers.
std::atomic<int> g_re6FinisherOf[kMaxSettingsRows]{};
constexpr int kRe6Finishers[8] = { CombatIndex("melee.free_re6_chris_finisher"), CombatIndex("melee.free_re6_leon_finisher"),
                                   CombatIndex("melee.free_re6_helena_finisher"), CombatIndex("melee.free_re6_piers_finisher"),
                                   CombatIndex("melee.free_re6_jake_finisher"), CombatIndex("melee.free_re6_sherry_finisher"),
                                   CombatIndex("melee.free_re6_ada_finisher"), CombatIndex("melee.free_re6_agent_finisher") };
// The combo's RE6 character: none, Chris, Leon, Helena, Jake, Sherry; the RE5 combos (Chris, Sheva): the game's Finisher Front (-1).
constexpr int kComboFinisher[kRe6ComboCount] = { 0, 0, 1, 2, 4, 5, -1, -1 };

// A Majini standing in a stagger that opens melee (its head stagger with a prompt, not the flinch: DmgHead's +0x24 0; the arm / leg
// hits, the stumbles).
// Staggered in the legs: its leg damage DmgLeg 0x70 (kneeling, its Leg Front / Back prompts).
bool LegStaggered(uintptr_t enemy) {
    uint32_t action = 0;
    return IsMajiniEnemy(enemy) && !EnemyOnGround(enemy) && mem::Read(enemy + 0x10E0, action) && action == 0x70;
}
bool Re6Staggered(uintptr_t enemy) {
    uint32_t action = 0;
    if (!IsMajiniEnemy(enemy) || EnemyOnGround(enemy) || !mem::Read(enemy + 0x10E0, action)) return false;
    if (action == 0x6E || action == 0x70 || action == 0x7D || action == 0x7E) return true;
    if (action != 0x6D) return false;
    uintptr_t actions = 0, act = 0;
    uint32_t variant = 0;
    return mem::Read(enemy + 0x10DC, actions) && actions && mem::Read(actions + 4 * 0x6D, act) && act && mem::Read(act + 0x24, variant) &&
           variant != 0;
}
struct Re6Chain {
    int first = -1, second = -1;
    int next[3] = { -1, -1, -1 };  // the blows after the second (the RE5 combos' five)
    bool asked = false, done = false;
    DWORD since = 0, ended = 0;
};
Re6Chain g_re6Chain;  // render thread
// The second blow started: a longer series goes on, that blow now its first and the next its second (pressed again, as for the second).
void Re6ChainAdvance(Re6Chain& c, bool started) {
    if (!started || c.next[0] < 0) return;
    c.first = c.second;
    c.second = c.next[0];
    c.next[0] = c.next[1];
    c.next[1] = c.next[2];
    c.next[2] = -1;
    c.asked = c.done = false;
    c.since = GetTickCount();
    c.ended = 0;
}

// A whole crate within reach in front of player 1 (SlideBreakCrates' kind), its base in `at` and its height above his feet.
uintptr_t CrateInFront(uintptr_t p, float* at, float& height) {
    uintptr_t om = 0, array = 0;
    uint32_t count = 0;
    float pos[3]{};
    if (!mem::SafeRead(reinterpret_cast<void*>(p + 0x30), pos, sizeof(pos)) ||
        !mem::Read(reinterpret_cast<uintptr_t>(mem::Rva(0xDB2720)), om) || !om || !mem::Read(om + 0x24, count) ||
        !mem::Read(om + 0x30, array) || !array || count > 4096)
        return 0;
    const uintptr_t onHit = reinterpret_cast<uintptr_t>(mem::Rva(kCrateOnHit));
    const float facing = YawOf(p);
    uintptr_t best = 0;
    float bestDist = kRe6CrateReach * kRe6CrateReach;
    for (uint32_t i = 0; i < count; ++i) {
        uintptr_t o = 0, vtable = 0, fn = 0;
        float c[3]{};
        if (!mem::Read(array + 4 * i, o) || !o || !mem::SafeRead(reinterpret_cast<void*>(o + 0x30), c, sizeof(c))) continue;
        const float dx = c[0] - pos[0], dz = c[2] - pos[2], d = dx * dx + dz * dz;
        if (d >= bestDist || std::fabs(Wrap(std::atan2(dx, dz) - facing)) > 1.2f || !mem::Read(o, vtable) ||
            !mem::Read(vtable + 0x104, fn) || fn != onHit)
            continue;
        uint8_t broken = 1;
        int16_t health = 0;
        if (!mem::Read(o + 0x19E0, broken) || broken || !mem::Read(o + 0x1364, health) || health <= 0) continue;
        bestDist = d;
        best = o;
        for (int k = 0; k < 3; ++k) at[k] = c[k];
        height = c[1] - pos[1];
    }
    return best;
}

// The environmental executions (below): the one an obstacle near `enemy` allows within the option's tolerance (g_envPlan), else -1.
struct EnvPlan {
    uintptr_t enemy = 0;
    int move = -1;
    float yaw = 0.0f;      // the pair's (towards the obstacle)
    float origin[3]{};     // player 1's place for it
    float height = 0.0f;   // from a height: the ledge's (player 1's height to the enemy's)
    DWORD tick = 0;
    bool ledge = false;    // a push off a ledge: its edge's plane (n towards player 1's side, d)
    float edgeN[2]{}, edgeD = 0.0f;
};
EnvPlan g_envPlan;  // the plan of the move about to start (game thread: the prompts; render thread: StartCombatMove), g_envLock
// The plans checked on the game thread every 100 ms (EnvExecTick): against an obstacle for the staggered enemy nearest player 1, and from
// a height; the render thread's starts (the RE6 melee, the free melee shortcuts) take them from here.
EnvPlan g_envWallCache, g_envHeightCache;
std::mutex g_envLock;

// The kick into the void (n° 40; user, 2026-11-16): started from the plan EnvExecutionFor made (a drop's edge beyond its enemy, the enemy
// within kLedgeKickReach of it): player 1 turned to the edge and slid onto the edge's normal 80 cm behind the enemy over its first 150 ms
// (offsets, the game's own root travel kept). At its blow (Strike -> LedgeKickFall) the enemy, dead (the fall), turned to him and blown off
// straight backwards by the game (0x52A); its first 250 ms carried along the edge's normal to 45 cm past the drop's invisible wall (its
// collision's last place moved with it, as the environmental pairs), then the game's gravity takes it down and it dies when it lands.
struct LedgeKick {
    uintptr_t enemy = 0;
    float n[2]{}, d = 0.0f;  // the edge's plane, n towards player 1's side
    ULONGLONG since = 0;
    float slide[2]{}, applied[2]{};  // player 1's offset to his place, applied so far
    ULONGLONG slideMs = 150;          // over that time (6 cm a frame at most)
    ULONGLONG fallSince = 0;          // the blow: the enemy carried over the edge
    float fallFrom[2]{}, fallWay = 0.0f;
};
LedgeKick g_ledgeKick;  // render thread
constexpr ULONGLONG kLedgeKickSlideMs = 150, kLedgeKickCarryMs = 250;

void MoveWithCollision(uintptr_t unit, const float (&place)[3]);  // below: PlaceUnit

void StartLedgeKick(uintptr_t p, uintptr_t target) {
    g_ledgeKick = {};
    EnvPlan plan;
    {
        std::lock_guard<std::mutex> guard(g_envLock);
        const bool fresh = g_envPlan.enemy == target && g_envPlan.ledge && GetTickCount() - g_envPlan.tick < 1500;
        const bool cached = !fresh && g_envWallCache.enemy == target && g_envWallCache.ledge && GetTickCount() - g_envWallCache.tick < 400;
        if (!fresh && !cached) {
            LOG("wesker moves: the kick into the void without a drop's edge known: played where he stands");
            return;
        }
        plan = fresh ? g_envPlan : g_envWallCache;
        g_envPlan.enemy = 0;
    }
    float pos[3]{};
    if (!mem::SafeRead(reinterpret_cast<void*>(p + 0x30), pos, sizeof(pos))) return;
    g_ledgeKick.enemy = target;
    g_ledgeKick.n[0] = plan.edgeN[0];
    g_ledgeKick.n[1] = plan.edgeN[1];
    g_ledgeKick.d = plan.edgeD;
    g_ledgeKick.since = GetTickCount64();
    g_ledgeKick.slide[0] = plan.origin[0] - pos[0];
    g_ledgeKick.slide[1] = plan.origin[2] - pos[2];
    g_ledgeKick.slideMs = std::max<ULONGLONG>(kLedgeKickSlideMs,
                                              static_cast<ULONGLONG>(std::hypot(g_ledgeKick.slide[0], g_ledgeKick.slide[1]) / 6.0f * 16.7f));
    const float yaw = plan.yaw;
    const float quat[4] = { 0.0f, std::sin(yaw * 0.5f), 0.0f, std::cos(yaw * 0.5f) };
    mem::SafeWrite(reinterpret_cast<void*>(p + 0x40), quat, sizeof(quat));
    mem::Write(p + 0x2A10, yaw);
    mem::Write(p + 0x1024, yaw);
    LOG("wesker moves: the kick into the void on %08X: player 1 turned to the edge (%.0f deg), slid %.0f cm to his place",
        static_cast<unsigned>(target), yaw * 57.2958f, std::hypot(g_ledgeKick.slide[0], g_ledgeKick.slide[1]));
}

// Strike: the kick's blow on its enemy - over the edge, dead when it lands. False: not the kick's enemy (its plain blow-off).
bool LedgeKickFall(uintptr_t enemy, int16_t left) {
    LedgeKick& k = g_ledgeKick;
    if (!k.enemy || k.enemy != enemy || GetTickCount64() - k.since > 3000) return false;
    float at[3]{};
    if (!mem::SafeRead(reinterpret_cast<void*>(enemy + 0x30), at, sizeof(at))) return false;
    if (left > 0) NoteTrainerMeleeKill(enemy);
    mem::Write<int16_t>(enemy + 0x1364, 0);
    const float dist = k.n[0] * at[0] + k.n[1] * at[2] + k.d;  // to the edge, on player 1's side
    const float back = std::atan2(k.n[0], k.n[1]);  // facing player 1: the straight flight backwards, over the edge
    const float quat[4] = { 0.0f, std::sin(back * 0.5f), 0.0f, std::cos(back * 0.5f) };
    mem::SafeWrite(reinterpret_cast<void*>(enemy + 0x40), quat, sizeof(quat));
    const float from[3] = { at[0] + k.n[0] * 100.0f, at[1], at[2] + k.n[1] * 100.0f };
    const DWORD now = GetTickCount();
    g_straightBlowTick = now ? now : 1;
    g_straightBlowUnit = enemy;
    const bool asked = MajiniBlowOffFrom(enemy, from, 1);
    k.fallSince = GetTickCount64();
    k.fallFrom[0] = at[0];
    k.fallFrom[1] = at[2];
    k.fallWay = std::max(0.0f, dist) + 45.0f;
    LOG("wesker moves: the kick into the void: %08X %.0f cm from the edge, blown off over it (%s), dead when it lands", static_cast<unsigned>(enemy),
        dist, asked ? "asked" : "refused");
    return true;
}

void TickLedgeKick() {
    LedgeKick& k = g_ledgeKick;
    if (!k.enemy) return;
    const ULONGLONG now = GetTickCount64();
    const uintptr_t p = actors::InGame() ? actors::Player(0) : 0;
    // Player 1's slide to his place.
    if (p && now - k.since <= k.slideMs + 50) {
        const float t = std::min(1.0f, static_cast<float>(now - k.since) / static_cast<float>(k.slideMs));
        float pos[3]{};
        if (mem::SafeRead(reinterpret_cast<void*>(p + 0x30), pos, sizeof(pos))) {
            const float dx = k.slide[0] * t - k.applied[0], dz = k.slide[1] * t - k.applied[1];
            if (std::fabs(dx) + std::fabs(dz) > 0.01f) {
                const float place[3] = { pos[0] + dx, pos[1], pos[2] + dz };
                MoveWithCollision(p, place);
                k.applied[0] += dx;
                k.applied[1] += dz;
            }
        }
    }
    // The enemy carried over the edge.
    if (k.fallSince) {
        float at[3]{};
        const float t = std::min(1.0f, static_cast<float>(now - k.fallSince) / static_cast<float>(kLedgeKickCarryMs));
        bool alive = false;
        for (uintptr_t u : actors::Enemies()) alive = alive || u == k.enemy;
        if (alive && mem::SafeRead(reinterpret_cast<void*>(k.enemy + 0x30), at, sizeof(at))) {
            const float place[3] = { k.fallFrom[0] - k.n[0] * k.fallWay * t, at[1], k.fallFrom[1] - k.n[1] * k.fallWay * t };
            MoveWithCollision(k.enemy, place);
        }
        if (t >= 1.0f || !alive) k = {};
    } else if (now - k.since > 3000) {
        k = {};
    }
}


int Re6ComboChoice() {
    const int character = Player1SettingsRow();  // (an imported character's own row)
    return character >= 0 && character < kMaxSettingsRows ? std::clamp(g_re6ComboOf[character].load(), 0, kRe6ComboCount - 1) : 0;
}

// The sprint attack apart from the combo (user, 2026-11-30: "'none' in the RE6 melee also prevents the sprint attack: can you separate
// them?"): its own "Aucune" (index 4); with the combo at "Aucun", the sprint attack alone stays (near an enemy, sprinting).
constexpr int kRe6SprintNone = 4;
bool Re6SprintAttackOn() {
    const int character = Player1SettingsRow();
    return character >= 0 && character < kMaxSettingsRows && g_re6SprintOf[character].load() != kRe6SprintNone;
}
// Something of the RE6 melee is on for the played character: the attack key's presses are watched.
bool Re6MeleeOn() { return Re6ComboChoice() || Re6SprintAttackOn(); }
// Sprinting with a sprint attack chosen: the press is the sprint attack's.
bool Re6SprintAttackNow() { return Player1Sprinting() && Re6SprintAttackOn(); }

// The game's prompts first (user, 2026-11-09: "below the prompts: with a prompt shown Chris did the RE6 melee"), and only from free
// movement (idle, walking, running, turning: actions up to 0x09), never over a game move in progress.
// A shown prompt always first, with or without stamina (user, 2026-11-12: "if the prompt shows I want the prompt's action; if the option is
// ticked and the prompt is gone, the tired kick" - a first version gave the tired blow before a shown prompt without stamina: reverted).
bool Re6MeleeFree(uintptr_t p) {
    uint32_t action = 0;
    return p && mem::Read(p + 0x10E0, action) && action <= 0x09 && !Re6MeleePromptShown();
}

bool Re6MeleeWouldTake(uintptr_t p) {
    if (!p || Re6OnGround() || !Re6MeleeOn() || PlayerInWeskerMove(p) || !Re6MeleeFree(p)) return false;
    float at[3]{}, height = 0.0f;
    // Sprinting with a sprint attack chosen: every press is the sprint attack's, enemy near or not, before the quick knife, "Tir sans viser"
    // and the quick shots on the attack key (user, 2026-11-30: "give the sprint attack priority over the other attack shortcuts: sprinting
    // the sprint attack, not sprinting what I chose - for Chris the knife").
    if (Re6SprintAttackNow()) return true;
    if (!Re6ComboChoice()) return false;  // the combo at "Aucun": the sprint attack alone
    // No other option on the attack key (AttackKeyTakenElsewhere): every press is the RE6 melee's, no enemy near too.
    return !AttackKeyTakenElsewhere() || NearestEnemy(p, Player1Sprinting() ? kRe6SprintReach : kRe6MeleeReach, at) ||
           CrateInFront(p, at, height);
}

bool Re6MeleeStart(uintptr_t p) {
    const int combo = Re6ComboChoice();
    const int character = Player1SettingsRow();
    const bool sprint = Re6SprintAttackNow();  // sprinting with "Aucune" as the sprint attack: the other blows, as standing
    if ((!combo && !sprint) || character < 0 || character >= kMaxSettingsRows) return false;
    float at[3]{};
    const uintptr_t enemy = NearestEnemy(p, sprint ? kRe6SprintReach : kRe6MeleeReach, at);
    const int pick = static_cast<int>(GetTickCount() / 7);  // the random choices
    int first = -1, second = -1, more[3] = { -1, -1, -1 };
    const char* why = "";
    float height = 0.0f;
    if (!enemy && CrateInFront(p, at, height)) {
        FacePlayerTowards(p, at);
        first = height > 50.0f ? kRe6CrateHigh : kRe6CrateLow;
        why = height > 50.0f ? "a crate above" : "a crate on the ground";
    } else if (!enemy && !sprint && AttackKeyTakenElsewhere()) {
        return false;  // the quick shot, "Tir sans viser" or the quick knife takes the press then (not over the sprint attack)
    } else {
        // An enemy near, or none with no other option on the attack key: the blows where he faces.
        float forward = 0.0f, left = 0.0f;
        Player1BodyDirection(forward, left);
        // No stamina: the tired blow first, whatever the enemy (user, 2026-11-12: "without stamina he does the tired kick, but on a
        // staggered enemy the kick does not start" - logged: the finisher picked, then refused for the stamina, four presses).
        if (!StaminaAllows()) {
            LOG("re6 melee: no stamina, %s on %08X %s", kCombat[kRe6Tired].name, static_cast<unsigned>(enemy),
                StartCombatMove(kRe6Tired, 0, true) ? "started" : "failed");  // chained: past the red arc's refusal, no targeting
            g_re6Chain = {};
            return true;
        } else if (sprint) {
            int choice = std::clamp(g_re6SprintOf[character].load(), 0, 3);
            if (g_re6SprintRandom[character].load()) choice = pick % 4;
            first = kRe6Sprints[choice];
            why = "sprinting";
        } else if (forward < -0.5f) {
            int choice = std::clamp(g_re6ElbowOf[character].load(), 0, 1);
            if (g_re6ElbowRandom[character].load()) choice = pick % 2;
            first = kRe6Elbows[choice];
            why = "backwards";
        } else if (enemy && Re6Staggered(enemy) && EnvCachedWall(enemy) >= 0) {
            // An obstacle near the staggered enemy ("Exécutions contre le décor (RE6)"): its execution against it (forced on it below). The
            // plan made on the game thread (the collision probe is the game's: never called from this render thread).
            const int env = EnvCachedWall(enemy);
            const bool started = StartCombatMove(env, enemy, false);
            LOG("re6 melee: %s on the staggered %08X %s", kCombat[env].name, static_cast<unsigned>(enemy), started ? "started" : "failed");
            g_re6Chain = {};
            return started;
        } else if (enemy && LegStaggered(enemy) && AxeFinisherIndex(enemy) < 0) {
            // Staggered in the legs by a shot or a blow (user, 2026-11-29: "after a Leg Front's stagger the attack plays a Finisher: it
            // should stay the leg - the Finisher until the last moment is only after RE9's axe counter"): what its Leg prompt plays.
            const bool back = BehindMajini(enemy, p);
            const bool played = PlayLegStaggerMove(p, enemy, back);
            LOG("re6 melee: %08X staggered in the legs: its Leg %s %s", static_cast<unsigned>(enemy), back ? "Back" : "Front",
                played ? "asked" : "refused");
            g_re6Chain = {};
            return played;
        } else if (enemy && Re6Staggered(enemy) && (FinisherKnifeOnly() || AxeFinisherIndex(enemy) >= 0) &&
                   KnifeFinisherMove(p, enemy, AxeFinisherBack(enemy, p)) >= 0) {
            // "Finishers : seulement avec un couteau" (user, 2026-11-19: "a native finisher during the rise when the option allows only the
            // knife finishers"), and RE9's axe counters' Majini: RE4 Remake's knife finisher, as the Finisher prompt's.
            const int k = KnifeFinisherMove(p, enemy, AxeFinisherBack(enemy, p));
            const bool started = StartCombatMove(k, enemy, false);
            LOG("re6 melee: the knife finisher %s on the staggered %08X %s", kCombat[k].name, static_cast<unsigned>(enemy),
                started ? "started" : "failed");
            g_re6Chain = {};
            return started;
        } else if (enemy && Re6Staggered(enemy) && !(FinisherKnifeOnly() && !KnifeForDecap(p, true))) {
            int choice = std::clamp(g_re6FinisherOf[character].load(), 0, 9);
            if (choice == 0 && kComboFinisher[combo] < 0) choice = 1;  // an RE5 combo's own: the game's Finisher Front
            if (choice == 1) {
                const bool played = PlayNativeMeleeMove(0x35);
                LOG("re6 melee: the game's Finisher Front on the staggered %08X %s", static_cast<unsigned>(enemy), played ? "asked" : "refused");
                g_re6Chain = {};
                return played;
            }
            first = kRe6Finishers[choice == 0 ? kComboFinisher[combo] : choice - 2];
            why = "a staggered enemy";
        } else if (Re6WeaponTwoHanded(p)) {
            first = kRe6Long1;
            second = kRe6Long2;
            why = "a two-handed weapon";
        } else {
            first = kRe6Combo[combo][0];
            second = kRe6Combo[combo][1];
            more[0] = kRe6Combo[combo][2];
            more[1] = kRe6Combo[combo][3];
            more[2] = kRe6Combo[combo][4];
            why = "the combo";
        }
    }
    const bool started = first >= 0 && StartCombatMove(first);
    LOG("re6 melee: %s (%s) %s", first >= 0 ? kCombat[first].name : "?", why, started ? "started" : "failed");
    g_re6Chain = {};
    if (started) {
        g_re6Chain.first = first;
        g_re6Chain.second = second;
        g_re6Chain.next[0] = more[0];
        g_re6Chain.next[1] = more[1];
        g_re6Chain.next[2] = more[2];
        g_re6Chain.since = GetTickCount();
    }
    return started;
}

void TickRe6Melee(uintptr_t p) {
    static bool was = false;
    static DWORD pending = 0;
    const bool held = p && Re6MeleeFireHeld();
    const bool edge = held && !was;
    was = held;
    // The knife repair's sharpening cut by the attack key (user, 2026-11-17), the RE6 melee's blow at once when it has one.
    if (edge && g_active.move == &kCombat[kKnifeRepairMove] && CutKnifeRepair("the attack key")) {
        g_re6Chain = {};
        pending = 0;
        if (Re6MeleeOn() && !Re6OnGround()) LOG("re6 melee: %s after the knife repair's cut", Re6MeleeStart(p) ? "started" : "failed");
        return;
    }
    Re6Chain& c = g_re6Chain;
    if (!p || !Re6MeleeOn()) {
        c = {};
        pending = 0;
        return;
    }
    const DWORD now = GetTickCount();
    if (c.first >= 0 && c.second >= 0 && !c.done) {
        const bool firstOn = PlayerInWeskerMove(p) && g_active.move == &kCombat[c.first];
        if (firstOn && c.asked) {
            uint32_t motion = 0;
            float frame = 0.0f, length = 0.0f;
            if (mem::Read(p + 0x384, motion) && (motion & 0xFFFF) == g_active.motion && mem::Read(p + 0x398, frame) &&
                mem::Read(p + 0x39C, length) && length > 0.0f && frame >= kCombat[c.first].to * length + 4.0f) {
                c.done = true;
                const bool started = StartCombatMove(c.second, 0, true);
                LOG("re6 melee: %s chained at frame %.0f %s", kCombat[c.second].name, frame, started ? "started" : "failed");
                Re6ChainAdvance(c, started);
            }
        } else if (!firstOn && now - c.since > 300) {
            if (c.asked) {
                c.done = true;
                const bool started = StartCombatMove(c.second);
                LOG("re6 melee: %s after the first %s", kCombat[c.second].name, started ? "started" : "failed");
                Re6ChainAdvance(c, started);
            } else if (!c.ended) {
                c.ended = now | 1;
            }
        }
    }
    if (edge && !Re6OnGround() && !Re6MeleePromptShown()) {
        if (c.first >= 0 && c.second >= 0 && !c.done) {
            if (PlayerInWeskerMove(p) && g_active.move == &kCombat[c.first]) {
                c.asked = true;
                return;
            }
            if (c.ended && now - c.ended < 500 && Re6MeleeFree(p)) {
                c.done = true;
                const bool started = StartCombatMove(c.second);
                LOG("re6 melee: %s pressed after the first %s", kCombat[c.second].name, started ? "started" : "failed");
                Re6ChainAdvance(c, started);
                return;
            }
        }
        if (Re6MeleeFree(p)) pending = now | 1;  // a parry on the same press cuts it (CutMoveForParry)
    }
    if (pending && now - pending >= 30) {
        pending = 0;
        const DWORD cut = g_parryCut.load(), parried = g_parryAt.load();
        if (parried && now - parried < 500) {
            LOG("re6 melee: the press left to the parry's riposte");
        } else if (!PlayerInWeskerMove(p) && Re6MeleeFree(p) && !(cut && now - cut < 500)) {
            Re6MeleeStart(p);
        }
    }
}

// The parry's cut done on the render thread before anything of the frame: the cut move's state (its blow, the RE6 chain) dropped,
// unless a riposte already started another move.
// A pair cut before its end: its victim let go (user, 2026-11-10: a prompt's move cut by the RE6 parry, "the enemy targeted by the
// prompt's synchronised attack plays it alone though Chris makes no attack on it"; logged: the Majini played its side 4 s, then lay
// down): the lock dropped, its collision and speed back, its Wait asked (a big one: its own Dmg, a stagger). Killed already: its corpse
// ends the fall (g_pairDying).
// Strike's Re6PairBlowsOff: the pair's lock and throw ended at the blow (collision and speed back), the blow-off asked after.
void EndPairForBlowOff(uintptr_t enemy) {
    // RE6's throw: its victim side's root travel over the next 8 frames, turned by the pair's yaw.
    g_blowDirOk = false;
    float frame = 0.0f, a[3]{}, b[3]{};
    if (g_pairLock.unit == enemy && mem::Read(enemy + 0x398, frame) && PairRootAt(g_pairLock.victimIndex, frame, a) &&
        PairRootAt(g_pairLock.victimIndex, frame + 8.0f, b)) {
        const float c = std::cos(g_pairLock.victimYaw), sn = std::sin(g_pairLock.victimYaw);
        const float lx = b[0] - a[0], lz = b[2] - a[2];
        const float wx = lx * c + lz * sn, wz = -lx * sn + lz * c, len = std::hypot(wx, wz);
        if (len > 1.0f) {
            g_blowDir[0] = wx / len;
            g_blowDir[1] = wz / len;
            g_blowDirOk = true;
        }
    }
    UnmirrorPairVictim();
    g_pairLock.unit = 0;
    g_pairVictim = 0;
    if (enemy == g_thrownUnit.load()) ReleaseThrown(true);
    LOG("wesker moves: %08X out of its pair at the blow, blown off", static_cast<unsigned>(enemy));
}

void ReleaseCutPair() {
    const uintptr_t e = g_pairVictim.load();
    UnmirrorPairVictim();
    g_pairLock.unit = 0;
    if (!e || e == g_pairDying.load()) return;
    bool alive = false;
    for (uintptr_t u : actors::Enemies()) alive = alive || u == e;
    g_pairVictim = 0;
    const PuppetClass* const puppet = e == g_puppet.load() ? g_puppetClass.load() : nullptr;
    if (puppet) EndPuppet(e, "the parry cut its pair");
    if (e == g_thrownUnit.load()) ReleaseThrown(alive);
    if (!alive) return;
    int action = -1;
    if (puppet) action = puppet->dmg[0];
    else if (IsMajiniEnemy(e)) action = PlayerActionNamed(e, "cEm10ActWait");
    const bool asked = action >= 0 && RequestEnemy(e, static_cast<uint32_t>(action));
    LOG("wesker moves: %08X let go, its pair cut by the parry (%s %X %s)", static_cast<unsigned>(e), puppet ? "its Dmg" : "its Wait",
        action, asked ? "asked" : "refused");
}

void TickParryCut() {
    if (!g_parryCutAsked.exchange(false)) return;
    g_re6Chain = {};
    if (!g_active.move || g_active.start != g_parryCutStart.load()) return;
    if (g_active.move->victim >= 0) ReleaseCutPair();
    SetReverseGrip(0);
    SetWeaponJointUnit(0, -1);
    ShowMoveWeapon(actors::InGame() ? actors::Player(0) : 0);
    EndStolenWeapon();
    StopMoveFlames();
    g_active = {};
    g_invulnerable = false;
}

// ---- The others hit (user, 2026-11-12: "in RE6 the enemies hit by an enemy thrown take damage and are thrown in the air - plainest with
// Chris's Head Flash, but every throw really; the weapon steals too: if the weapon's blow touches other enemies, they take damage, not only
// the one aimed at"). A thrown body: the victim held in step by the move (g_thrownUnit, else the pair's g_active.only), followed until 1.5 s
// after the move (its blow-off flight): while its hips fly faster than kBodySpeed, every other enemy its hips or its head touch (their hurt
// boxes; an enemy without any: near its middle) takes the slider's damage once and, a Majini, is blown off away from the impact. A stolen weapon: in its final blow, every other
// enemy the weapon itself touches is struck as the move's target is (TickWeaponSwing, Strike: the move's row of the table). The thrown
// bodies never below 1 health but for a Majini blown off (it dies when it lands).
// Only once it is thrown (user, 2026-11-12: "it works but too much: the others must be hit only during the throw of Chris's head flash,
// not by every movement of the Majini while it is lifted over his head - for the others too, the Majini becomes a projectile when it
// flies, not during the preparation"): from the move's hit window on (the throw's release / impact), then its flight after the move.
// The stolen weapon: only in the move's hit window, its final blow (user: "the weapon's movement during the steal must not hurt, only
// the final blow; the same on the special counters against axes, clubs and wrenches").
constexpr float kBodySpeed = 250.0f;  // cm/s
constexpr float kBodyRadius = 40.0f;
// "Dégâts des ennemis projetés sur les autres" (user, 2026-11-12: a slider in the melee swap page): on by default, 300.
Feature* g_bodyDamage = nullptr;

struct OthersHit {
    uintptr_t hit[16]{};
    int hits = 0;
    bool Has(uintptr_t e) const {
        for (int k = 0; k < hits; ++k)
            if (hit[k] == e) return true;
        return false;
    }
};
struct ThrownBody {
    uintptr_t victim = 0;
    DWORD until = 0, lastTick = 0;
    float last[3]{};
    bool have = false;
    bool launched = false;  // the move's hit window reached: a projectile from then on
    OthersHit others;
};
ThrownBody g_body;           // render thread
const CombatMove* g_swingMove = nullptr;
OthersHit g_swing;

bool TouchesOther(uintptr_t e, const float (*points)[3], int count, float radius) {
    float boxes[32][6];
    const int n = HurtBoxes(e, boxes, 32);
    if (!n) {  // no hurt shape on: its middle
        float at[3]{};
        if (!mem::SafeRead(reinterpret_cast<void*>(e + 0x30), at, sizeof(at))) return false;
        for (int k = 0; k < count; ++k)
            if (std::hypot(points[k][0] - at[0], points[k][2] - at[2]) <= radius + 25.0f && std::fabs(points[k][1] - (at[1] + 90.0f)) <= 90.0f)
                return true;
        return false;
    }
    for (int k = 0; k < count; ++k)
        for (int i = 0; i < n; ++i)
            if (BoxDistance(points[k], boxes[i], boxes[i] + 3) <= radius) return true;
    return false;
}

void HitOther(uintptr_t p, uintptr_t e, const float* from, int damage, const char* what) {
    int16_t health = 0;
    if (!mem::Read(e + 0x1364, health) || health <= 0) return;
    const bool majini = IsMajiniEnemy(e) && !BigEnemyClass(e);
    int left = std::max(0, health - std::max(damage, 0));
    if (!majini && left < 1) left = 1;  // its own death needs the game's hit: left to the next one
    mem::Write<int16_t>(e + 0x1364, static_cast<int16_t>(left));
    uint8_t pad = 0;
    if (mem::Read(p + 0x2D9C, pad)) mem::Write<int32_t>(e + 0x136C, pad);
    const bool flown = majini && MajiniBlowOffFrom(e, from, 0);
    if (majini && !flown && left < 1) mem::Write<int16_t>(e + 0x1364, 1);
    if (flown && left < 1) NoteTrainerMeleeKill(e);
    LOG("re6 others hit: %s on %08X, health %d -> %d%s", what, static_cast<unsigned>(e), health, left, flown ? ", blown off" : "");
}

bool Re9WallMove(const char* id) { return std::strncmp(id, "melee.free_re9_wall_", 20) == 0; }
void TickThrownBody(uintptr_t p) {
    // RE9's wall executions: its body against the wall hits nobody (user, 2026-11-17: the others near it were blown off by it).
    // RE9's axe counters neither (user, 2026-11-19: "no projection with the axe" - a countered Majini blew another one off and killed it).
    if (g_active.move && (Re9WallMove(g_active.move->id) || std::strncmp(g_active.move->id, "melee.free_re9_axe_", 19) == 0)) {
        g_body = ThrownBody{};
        return;
    }
    const DWORD now = GetTickCount();
    const uintptr_t held = g_thrownUnit.load(std::memory_order_relaxed);
    const uintptr_t victim = g_active.move ? (held ? held : g_active.only) : 0;
    if (victim && victim != g_body.victim) {
        g_body = ThrownBody{};
        g_body.victim = victim;
    }
    if (victim && victim == g_body.victim) g_body.until = now + 1500;
    if (!g_body.victim || !p) return;
    if (static_cast<int32_t>(now - g_body.until) > 0) {
        g_body = ThrownBody{};
        return;
    }
    if (!g_body.launched && victim == g_body.victim && g_active.move && g_active.seen && g_active.move->from <= g_active.move->to) {
        uint32_t motion = 0;
        float frame = 0.0f, length = 0.0f;
        if (mem::Read(p + 0x384, motion) && motion == g_active.motion && mem::Read(p + 0x398, frame) && mem::Read(p + 0x39C, length) &&
            length > 0.0f && frame / length >= g_active.move->from) {
            g_body.launched = true;
            LOG("re6 others hit: %08X thrown (%s at %.2f)", static_cast<unsigned>(g_body.victim), g_active.move->name, frame / length);
        }
    }
    float points[2][3]{};
    if (!JointWorldById(g_body.victim, 0, points[0])) return;
    const DWORD dt = now - g_body.lastTick;
    const bool fast = g_body.have && dt > 0 && dt < 250 &&
                      std::sqrt((points[0][0] - g_body.last[0]) * (points[0][0] - g_body.last[0]) +
                                (points[0][1] - g_body.last[1]) * (points[0][1] - g_body.last[1]) +
                                (points[0][2] - g_body.last[2]) * (points[0][2] - g_body.last[2])) * 1000.0f / static_cast<float>(dt) >
                          kBodySpeed;
    std::memcpy(g_body.last, points[0], sizeof(g_body.last));
    g_body.lastTick = now;
    g_body.have = true;
    if (!fast || !g_body.launched || !g_bodyDamage || !g_bodyDamage->enabled) return;
    const int count = JointWorldById(g_body.victim, 4, points[1]) ? 2 : 1;
    for (uintptr_t e : actors::Enemies()) {
        if (e == g_body.victim || g_body.others.Has(e) || g_body.others.hits >= 16) continue;
        int16_t health = 0;
        if (!mem::Read(e + 0x1364, health) || health <= 0 || !TouchesOther(e, points, count, kBodyRadius)) continue;
        g_body.others.hit[g_body.others.hits++] = e;
        HitOther(p, e, points[0], static_cast<int>(g_bodyDamage->value), "the thrown body");
    }
}

// The weapon itself (user, 2026-11-12: "the weapon went through three enemies but only one was hurt"; "the damage should come from the
// weapon, not from a joint - as if it were a knife blow"): its model's box (rModel uModel +0xA80: +0xD0 min, +0xE0 max, in the weapon's
// own frame) along its longest axis, through its world matrix (+0xA0: rows X / Y / Z, then its place; the stolen one's made from player
// 1's hand by player.cpp's hook) - the handle and the blade where they are drawn. Read live on eight Majini's weapons (2026-11-12): that
// line passes 5-10 cm from the holding wrist, while the weapon's origin is 31-134 cm from it (the first version tested the origin and
// the hand: the blade was missed). Its thickness: the box's larger other half-extent (5-20 cm).
bool WeaponSegment(uintptr_t weapon, float (&a)[3], float (&b)[3], float& radius) {
    uintptr_t model = 0;
    float w[16]{}, lo[3]{}, hi[3]{};
    if (!weapon || !mem::SafeRead(reinterpret_cast<void*>(weapon + 0xA0), w, sizeof(w)) || !mem::Read(weapon + 0xA80, model) || !model ||
        !mem::SafeRead(reinterpret_cast<void*>(model + 0xD0), lo, sizeof(lo)) || !mem::SafeRead(reinterpret_cast<void*>(model + 0xE0), hi, sizeof(hi)))
        return false;
    float ext[3]{};
    int axis = 0;
    for (int c = 0; c < 3; ++c) {
        ext[c] = hi[c] - lo[c];
        if (!std::isfinite(ext[c]) || ext[c] < 0.0f || ext[c] > 400.0f || !std::isfinite(w[12 + c])) return false;
        if (ext[c] > ext[axis]) axis = c;
    }
    float la[3]{}, lb[3]{};
    for (int c = 0; c < 3; ++c) la[c] = lb[c] = (lo[c] + hi[c]) * 0.5f;
    la[axis] = lo[axis];
    lb[axis] = hi[axis];
    const auto world = [&w](const float* l, float (&out)[3]) {
        for (int c = 0; c < 3; ++c) out[c] = l[0] * w[c] + l[1] * w[4 + c] + l[2] * w[8 + c] + w[12 + c];
    };
    world(la, a);
    world(lb, b);
    const float scale = std::sqrt(w[0] * w[0] + w[1] * w[1] + w[2] * w[2]);
    float thick = 0.0f;
    for (int c = 0; c < 3; ++c)
        if (c != axis) thick = std::max(thick, ext[c] * 0.5f);
    radius = std::clamp(thick * (std::isfinite(scale) && scale > 0.1f ? scale : 1.0f), 5.0f, 20.0f);
    return true;
}

// The final blow only (user, 2026-11-12: "the weapon's movement during the steal must not hurt, only the final blow; the same on the
// special counters against axes, clubs and wrenches"): the move's hit window, and kSwingMargin of the motion either side of it while the
// weapon's far end swings faster than kSwingSpeed. Between two frames the weapon is swept (a fast swing crosses a body in one frame).
constexpr float kSwingMargin = 0.03f;   // parts of the motion
constexpr float kSwingSpeed = 300.0f;   // cm/s
struct SwingTrace {
    bool have = false;
    float a[3]{}, b[3]{};
    DWORD tick = 0;
};
SwingTrace g_swingLast;  // render thread

void TickWeaponSwing(uintptr_t p, const CombatMove& active, float part) {
    uintptr_t weapon = 0;
    float a[3]{}, b[3]{}, radius = 0.0f;
    if (StealFrame(active.id) < 0.0f || !g_stolenFrom || active.from > active.to || !mem::Read(g_stolenFrom + 0x1B6C, weapon) ||
        !WeaponSegment(weapon, a, b, radius)) {
        g_swingLast.have = false;
        return;
    }
    if (g_swingMove != &active) {
        g_swingMove = &active;
        g_swing = OthersHit{};
        g_swingLast.have = false;
    }
    const DWORD now = GetTickCount();
    const DWORD dt = now - g_swingLast.tick;
    const bool previous = g_swingLast.have && dt > 0 && dt < 250;
    float speed = 0.0f;
    if (previous) {
        const float da = std::sqrt((a[0] - g_swingLast.a[0]) * (a[0] - g_swingLast.a[0]) + (a[1] - g_swingLast.a[1]) * (a[1] - g_swingLast.a[1]) +
                                   (a[2] - g_swingLast.a[2]) * (a[2] - g_swingLast.a[2]));
        const float db = std::sqrt((b[0] - g_swingLast.b[0]) * (b[0] - g_swingLast.b[0]) + (b[1] - g_swingLast.b[1]) * (b[1] - g_swingLast.b[1]) +
                                   (b[2] - g_swingLast.b[2]) * (b[2] - g_swingLast.b[2]));
        speed = std::max(da, db) * 1000.0f / static_cast<float>(dt);
    }
    float fromA[3]{}, fromB[3]{};
    std::memcpy(fromA, previous ? g_swingLast.a : a, sizeof(fromA));
    std::memcpy(fromB, previous ? g_swingLast.b : b, sizeof(fromB));
    std::memcpy(g_swingLast.a, a, sizeof(a));
    std::memcpy(g_swingLast.b, b, sizeof(b));
    g_swingLast.tick = now;
    g_swingLast.have = true;
    const bool inWindow = part >= active.from && part <= active.to;
    const bool nearWindow = part >= active.from - kSwingMargin && part <= active.to + kSwingMargin;
    if (!nearWindow || (!inWindow && speed < kSwingSpeed)) return;
    // The weapon now and where it went through since the last frame: 3 sweeps of 11 points along it.
    constexpr int kSweeps = 3, kAlong = 11;
    float points[kSweeps * kAlong][3]{};
    int count = 0;
    for (int s = 1; s <= kSweeps; ++s) {
        const float t = static_cast<float>(s) / kSweeps;
        for (int k = 0; k < kAlong; ++k) {
            const float u = static_cast<float>(k) / (kAlong - 1);
            for (int c = 0; c < 3; ++c) {
                const float ea = fromA[c] + (a[c] - fromA[c]) * t, eb = fromB[c] + (b[c] - fromB[c]) * t;
                points[count][c] = ea + (eb - ea) * u;
            }
            ++count;
        }
    }
    // Each one hit as the move's target is (user, 2026-11-12: "the stolen weapon's damage must be the same for every enemy hit: the
    // counter's or the steal's row decides the damage, the criticals... of every enemy hit"): Strike, the move's row of the free melee
    // table (damage, critical, one-hit kill, reaction).
    for (uintptr_t e : actors::Enemies()) {
        if (e == g_active.only || e == g_stolenFrom || g_swing.Has(e) || g_swing.hits >= 16) continue;
        int16_t health = 0;
        if (!mem::Read(e + 0x1364, health) || health <= 0 || !TouchesOther(e, points, count, radius)) continue;
        g_swing.hit[g_swing.hits++] = e;
        LOG("re6 others hit: the stolen weapon's blow on %08X at %.2f (window %.2f-%.2f), %.0f cm/s, radius %.0f cm", static_cast<unsigned>(e),
            part, active.from, active.to, speed, radius);
        PlayMoveImpact(active, e);
        Strike(p, e, active);
    }
}

void TickLeonAltSlash() {
    const uintptr_t p = actors::InGame() ? actors::Player(0) : 0;
    uint32_t action = 0, motion = 0;
    float frame = 0.0f;
    uintptr_t knife = 0;
    // Leon's motion asked only in the knife's blow (2026-11-16: asked every frame with no player at the title screen, its "no room" toast
    // thousands of times, and his list kept in Chris's lists without the option).
    const bool slash = p && g_leonAltSlash.load(std::memory_order_relaxed) && mem::Read(p + 0x10E0, action) && action == 0x1E;
    const uint32_t leon = slash ? MoveMotion(kRe4LeonBank, 0x02) : 0;
    const bool sweep = slash && mem::Read(p + 0x384, motion) && leon && (motion & 0xFFFF) == (leon & 0xFFFF) && mem::Read(p + 0x398, frame) &&
                       frame >= 9.0f && frame <= 18.0f && mem::Read(p + 0x2634, knife) && knife;
    // RE9's axe pierce (movement.cpp's postures: its thrust's frames) arms the axe the same way.
    const uintptr_t armed = sweep ? knife : g_re9AxeArmed.load(std::memory_order_relaxed);
    if (g_leonArmedKnife.exchange(armed) != armed && armed) LOG("%s arms the blade (frame %.1f)", sweep ? "alternative knife: Leon's sweep" : "RE9's axe pierce", frame);
}

// The knife's flag test (VA 0xB9E182, cmp byte [esi + 0x1BEC], 0 then je): "set" for the knife in Leon's sweep.
__declspec(naked) void KnifeArmStub() {
    __asm {
        push eax
        mov eax, dword ptr [g_leonArmedKnife]
        cmp esi, eax
        pop eax
        je forced
        cmp byte ptr [esi + 0x1BEC], 0
        jmp dword ptr [g_knifeFlagBack]
    forced:
        test esp, esp  // ZF clear: not "zero", the arming goes on
        jmp dword ptr [g_knifeFlagBack]
    }
}

mem::Patch* g_knifeFlagPatch = nullptr;

bool EnsureKnifeArmHook() {
    if (g_knifeFlagPatch) return g_knifeFlagPatch->IsApplied() || g_knifeFlagPatch->Apply();
    uint8_t* site = mem::Rva(0x79E182);
    const std::vector<uint8_t> original = { 0x80, 0xBE, 0xEC, 0x1B, 0x00, 0x00, 0x00 };
    if (std::memcmp(site, original.data(), original.size()) != 0 || site[7] != 0x0F || site[8] != 0x84) {
        LOG("alternative knife: unexpected knife flag test %s", mem::Hex(site, 9).c_str());
        return false;
    }
    g_knifeFlagBack = site + 7;
    const int32_t rel = static_cast<int32_t>(reinterpret_cast<uintptr_t>(&KnifeArmStub) - reinterpret_cast<uintptr_t>(site + 5));
    std::vector<uint8_t> patched = { 0xE9 };
    for (int i = 0; i < 4; ++i) patched.push_back(static_cast<uint8_t>(rel >> (8 * i)));
    patched.push_back(0x90);
    patched.push_back(0x90);
    g_knifeFlagPatch = new mem::Patch("alternative knife: the blade armed in Leon's sweep", site, original, patched);
    return g_knifeFlagPatch->Apply();
}

}  // namespace
// movement.cpp's RE9 axe pierce (its posture): the axe's blade armed over the thrust (0: not), as Leon's sweep (TickLeonAltSlash).
void SetRe9AxeArmed(uintptr_t knife) {
    if (knife && !EnsureKnifeArmHook()) return;
    g_re9AxeArmed = knife;
}
namespace {

// A Majini's plaga eating parried with the knife (user, 2026-11-15: "make the knife parry different against its attack where it eats me: play
// the grab bound to Space now [Leon's RE4 Remake grab parry B], the knife reversed as RE6's moves; give it its fall backwards when Chris pulls
// the knife out"): Leon's grab parry B (re4r_leon_grab_moves.lmt 3: the knife up in its head from frame 12, held there, pulled out over
// 104-116 - the right hand's path) on player 1, the Majini held still in its eating (its unit speed near 0) until kPlagaPull, then its
// cEm10ActDmgCounterPlagaB.
// Since 2026-11-16 Leon's grab parry A (re4r_leon_grab_moves.lmt 2; user: "in B Chris falls on his knees but the frozen parasite does not
// follow: take the one just above"): standing, his right hand thrust up to 1.6 m and 35 cm ahead over frames 6-12, held there, pulled
// back fast from 93 (scratchpad parry_a.py).
constexpr const char* kPlagaParryMove = "melee.free_leon_r_grab_parry";
constexpr float kPlagaPull = 93.0f;
// Held in its attack with its jaws open (user, 2026-11-16: "it stays frozen with its mouth closed: keep it frozen in its attack but with its
// mouth open, logical for a counter"): the jaw is its own unit (the Majini's +0x1F9C, vtable RVA 0xB716D0) playing its own motion in step
// with the Majini's (EatStart: Majini 0x814 / plaga 0x14, 175 frames) on its own clock, which went on and closed it. In EatStart its jaws
// (the plaga's joints 10 / 13) are 43 cm apart at frame 0, 15 at 15, 136 at 27, 90 at 49 (it bites at 50: AtkPlagaEat, where it caught
// Chris in the parry's own frame - user: "sometimes Chris does not play his move, only the sound, the parasite backs off at once"):
// both units put back at frame 27 of EatStart and held there.
// Frame 35 since 2026-11-16 (user: "at 27 its head is still a little up as it prepares: a few frames later, leaning towards Chris as
// when it bites"): its jaws still 115 cm apart there.
// 35, 41, 46 ("later"; all seen through the stuck cross-fade, PlagaBiteBlend), then the bite's frame 5 "too low now, some fifteen frames
// earlier" (user): EatStart's frame 58 - in the bite recorded its mouth 142 cm up, 30 cm ahead of its neck, its jaws about 120 cm apart
// (its bite then came at 65; the bite's frame 5: 124 cm up).
// 58 then "7 frames lower again: in between" (user): 65, its mouth about 137 cm up and wide open where the bite took over.
constexpr float kPlagaOpenFrame = 65.0f;
// In AtkPlagaEat's motion (0x818, 303 frames): its head lowest over frames 14-19 (recorded 2026-11-16, plaga_counter_rec.py: 127 cm at its
// frame 1, 112 at 14-19), the bite on its victim's head.
// 14 then 60 were never seen as such (the cross-fade from EatStart's pose stayed: PlagaBiteBlend). The bite recorded (scratchpad
// plaga_bite.jsonl, its jaw's joints 10 / 13 from its neck 0): its mouth 52 cm ahead of its neck and 124 cm up at frames 4-9, its jaws 110
// cm apart at 4 closing to 27 at 9 (on the head), then 115-135 cm up, 31-38 ahead, 39-52 open to its end. Frame 5: the catch, open.
constexpr float kPlagaBiteFrame = 5.0f;
struct PlagaParried {
    uintptr_t unit = 0;
    float speed = 1.0f;
    DWORD since = 0;
    bool seen = false;
    uintptr_t jaw = 0;  // its plaga's own unit
    float jawSpeed = 1.0f;
    bool toldBite = false;
    bool startSeen = false;  // his move's early frames seen (the pull frame counts after them)
    float place[3] = {};      // where it is held (its root travel moved it when its frame was set back: user, 2026-11-16 "the distance
    bool placed = false;      // seems irregular")
    int recover = 0;  // caught all the same: 1 freed by its counter, 2 the parry played again
    DWORD recoverAt = 0;
};

// Its bite's catch in the parry's own frame (user, 2026-11-16: "still, not often, Chris's move is cut on the parasite's counter"; logged: the
// parry seen at the bite's damage, player 1 held 0x80000000 15 ms later): for 0.5 s after the parry, the parried Majini's AtkPlagaEat request
// and player 1's held states (0x80000000, the grab hit's 0x84) are refused (parry.cpp, from action_log.cpp's request hooks).
std::atomic<uintptr_t> g_plagaParryUnit{ 0 };
std::atomic<DWORD> g_plagaParryTick{ 0 };
std::atomic<uintptr_t> g_plagaHeldUnit{ 0 };  // the parried Majini while it is held (its contacts dropped)
std::atomic<uintptr_t> g_plagaHeldJaw{ 0 };   // its plaga's unit then

bool PlagaParryFresh() {
    const DWORD t = g_plagaParryTick.load(std::memory_order_relaxed);
    return t && GetTickCount() - t < 500;
}

}  // namespace

const char* EnemyActionName(uintptr_t unit, uint32_t action);  // licker.cpp: an action's class name

bool PlagaParryRefusesEnemy(uintptr_t enemy, int action) {
    // For the whole hold too (frozen at EatStart's 58, past where it may bite).
    const bool held = enemy && enemy == g_plagaHeldUnit.load(std::memory_order_relaxed);
    if ((!PlagaParryFresh() || enemy != g_plagaParryUnit.load(std::memory_order_relaxed)) && !held) return false;
    if (std::strcmp(EnemyActionName(enemy, static_cast<uint32_t>(action)), "cEm10ActAtkPlagaEat") != 0) return false;
    LOG("wesker moves: the parried parasite %08X's bite %X refused", static_cast<unsigned>(enemy), action);
    return true;
}

uintptr_t PlagaParriedUnit() { return g_plagaHeldUnit.load(std::memory_order_relaxed); }  // player.cpp: no contacts with it while held
bool PlagaBitePoseUnit(uintptr_t unit) {
    return unit == g_plagaHeldUnit.load(std::memory_order_relaxed) || unit == g_plagaHeldJaw.load(std::memory_order_relaxed);
}

// swaps.cpp's SetMotion hook: the bite's motion on the held plaga with no cross-fade (user, 2026-11-16: "still very high, it has not come
// down" - read live: the held pose's mouth 156 cm up and 95 cm open where the bite's frame 60 has it at 124 and 48: frozen at a time scale
// of 0.01, the cross-fade from EatStart's pose never went on). 0.01 frame (0 is the layer's default blend).
void PlagaBiteBlend(uintptr_t unit, uint32_t layer, uint32_t motion, uint32_t& blend) {
    if (layer != 0 || !unit || ((motion & 0xFF) != 0x18 && (motion & 0xFF) != 0x14) || !PlagaBitePoseUnit(unit)) return;  // EatStart too
    const float frames = 0.01f;
    std::memcpy(&blend, &frames, sizeof(blend));
}

bool PlagaParryRefusesHit() {  // player.cpp: player 1's pending hit (the bite's grab hit) ignored
    if (!PlagaParryFresh()) return false;
    LOG("wesker moves: player 1's pending hit ignored (the parasite parried)");
    return true;
}

bool PlagaParryRefusesClaim() {  // grabs.cpp: the grab manager's claim on player 1
    if (!PlagaParryFresh()) return false;
    LOG("wesker moves: the grab claim on player 1 refused (the parasite parried)");
    return true;
}

bool PlagaParryRefusesHold(uintptr_t player, int action) {
    if (!PlagaParryFresh() || player != actors::Player(0) || (static_cast<uint32_t>(action) != 0x80000000u && action != 0x84)) return false;
    LOG("wesker moves: player 1's held state %X refused (the parasite parried)", static_cast<unsigned>(action));
    return true;
}

namespace {

// The plaga's own unit of a Majini, 0 if none (its class's vtable checked).
uintptr_t PlagaJawUnit(uintptr_t majini) {
    uintptr_t jaw = 0, vtable = 0;
    return majini && mem::Read(majini + 0x1F9C, jaw) && jaw && mem::Read(jaw, vtable) &&
                   vtable == reinterpret_cast<uintptr_t>(mem::Rva(0xB716D0))
               ? jaw
               : 0;
}
PlagaParried g_plagaParried;  // render thread

void TickPlagaParried(uintptr_t p) {
    PlagaParried& h = g_plagaParried;
    if (!h.unit) {
        g_plagaHeldUnit = 0;
        g_plagaHeldJaw = 0;
        return;
    }
    bool alive = false;
    for (uintptr_t u : actors::Enemies()) alive = alive || u == h.unit;
    if (!alive) {
        h = {};
        return;
    }
    if (h.jaw && PlagaJawUnit(h.unit) != h.jaw) h.jaw = 0;  // its plaga gone
    // Never negative (2026-11-16: since = now | 1 one more than the tick: "4294967295 ms", let go at once as if 5 s had gone by).
    const DWORD held = static_cast<int32_t>(GetTickCount() - h.since) > 0 ? GetTickCount() - h.since : 0;
    bool release = held > 5000;
    const char* why = release ? "5 s" : "";
    float frame = 0.0f;
    if (p && PlayerInWeskerMove(p) && g_active.move && std::strcmp(g_active.move->id, kPlagaParryMove) == 0) {
        h.seen = true;
        // Its pull once his move's own start was seen (2026-11-16: let go 0 ms after a parry, his layer still at the frame 100 of the last one).
        if (mem::Read(p + 0x398, frame) && frame < kPlagaPull - 30.0f) h.startSeen = true;
        if (h.startSeen && frame >= kPlagaPull) {
            release = true;
            why = "the knife pulled out";
        }
    } else if (h.seen || held > 1500) {
        release = true;  // the move over, or never started
        why = h.seen ? "his move over" : "his move never seen";
    }
    // Caught all the same in the parry's first moments (user, 2026-11-16: "another cut" - its bite connected at EatStart's frame 50 drives
    // player 1 in its event 0x80000000 a few ms after the parry, with no request, claim or hit of his to refuse): freed by its counter
    // (DmgCounterPlagaB ends its event: player 1 back in action 0 within 5 ms), then the Majini's EatStart asked again (held at its open
    // jaws) and Leon's parry played again, once.
    uint32_t theirs = 0;
    if (p) mem::Read(p + 0x10E0, theirs);
    const bool caught = theirs == 0x80000000 || theirs == 0x84;
    const DWORD now = GetTickCount();
    if (caught && h.recover == 0 && held < 400) {
        h.recover = 1;
        h.recoverAt = now;
        const int counter = PlayerActionNamed(h.unit, "cEm10ActDmgCounterPlagaB");
        const bool asked = counter >= 0 && RequestEnemy(h.unit, static_cast<uint32_t>(counter));
        LOG("wesker moves: the parasite %08X caught player 1 all the same (%u ms after the parry): its counter %s to free him, the parry again",
            static_cast<unsigned>(h.unit), static_cast<unsigned>(held), asked ? "asked" : "refused");
        // Still frozen in its place (user, 2026-11-16: "in a cut Chris is forced into his move but the parasite backs off as if hit":
        // its counter at its own speed moved it 36 cm in 6 ms); its counter's request frees him all the same.
        mem::Write(h.unit + 0xFD4, 0.01f);
        if (h.jaw) mem::Write(h.jaw + 0xFD4, 0.01f);
        if (h.placed) mem::SafeWrite(reinterpret_cast<void*>(h.unit + 0x30), h.place, sizeof(h.place));
        return;
    }
    if (h.recover == 1) {
        if (p && !caught && theirs != 0x81) {
            constexpr int k = CombatIndex(kPlagaParryMove);
            const int again = PlayerActionNamed(h.unit, "cEm10ActAtkPlagaEatStart");
            const bool start = again >= 0 && RequestEnemy(h.unit, static_cast<uint32_t>(again));
            g_plagaParryTick = now | 1;
            const bool played = StartCombatMove(k, h.unit, true);
            h.recover = 2;
            h.since = now ? now : 1;
            h.seen = false;
            h.startSeen = false;
            LOG("wesker moves: player 1 free (action %X, %u ms later): the parasite's EatStart %s, the parry %s", theirs,
                static_cast<unsigned>(now - h.recoverAt), start ? "asked" : "refused", played ? "played again" : "refused");
            if (played) {
                mem::Write(h.unit + 0xFD4, 0.01f);
                if (h.jaw) mem::Write(h.jaw + 0xFD4, 0.01f);
                if (h.placed) mem::SafeWrite(reinterpret_cast<void*>(h.unit + 0x30), h.place, sizeof(h.place));
                return;
            }
            release = true;
            why = "the parry not played again";
        } else if (now - h.recoverAt > 600) {
            release = true;
            why = "player 1 not freed";
        } else {
            mem::Write(h.unit + 0xFD4, 0.01f);  // its counter freeing him, frozen in its place
            if (h.jaw) mem::Write(h.jaw + 0xFD4, 0.01f);
            if (h.placed) mem::SafeWrite(reinterpret_cast<void*>(h.unit + 0x30), h.place, sizeof(h.place));
            return;
        }
    }
    if (!release && !h.seen && caught) {
        release = true;
        why = "player 1 caught";
    }
    if (!release) {
        mem::Write(h.unit + 0xFD4, 0.01f);
        if (h.jaw) mem::Write(h.jaw + 0xFD4, 0.01f);
        if (h.placed) mem::SafeWrite(reinterpret_cast<void*>(h.unit + 0x30), h.place, sizeof(h.place));
        uint32_t its = 0;
        float at = 0.0f;
        if (held < 600 && mem::Read(h.unit + 0x10E0, its) && mem::Read(h.unit + 0x398, at)) {
            const char* name = EnemyActionName(h.unit, its);
            uint32_t motion = 0;
            mem::Read(h.unit + 0x384, motion);
            const float want = (motion & 0xFF) == 0x18 ? kPlagaBiteFrame : kPlagaOpenFrame;  // its bite's motion, else its EatStart's
            if (std::strcmp(name, "cEm10ActAtkPlagaEatStart") == 0 && std::fabs(at - want) > 0.5f) {  // restarted: to its held frame
                mem::Write(h.unit + 0x398, want);
                if (h.jaw) mem::Write(h.jaw + 0x398, want);
                LOG("wesker moves: the parasite %08X's EatStart (motion %X) at its frame %.1f: held at %.0f", static_cast<unsigned>(h.unit),
                    motion, at, want);
            } else if (std::strcmp(name, "cEm10ActAtkPlagaEat") == 0 && !h.toldBite) {
                h.toldBite = true;
                LOG("wesker moves: the parasite %08X bites all the same (its queued AtkPlagaEat, %u ms after the parry)", static_cast<unsigned>(h.unit),
                    static_cast<unsigned>(held));
            }
        }
        return;
    }
    mem::Write(h.unit + 0xFD4, h.speed);
    if (h.jaw) mem::Write(h.jaw + 0xFD4, h.jawSpeed);
    if (h.placed && p) {
        float me[3]{}, its[3]{};
        if (mem::SafeRead(reinterpret_cast<void*>(p + 0x30), me, sizeof(me)) && mem::SafeRead(reinterpret_cast<void*>(h.unit + 0x30), its, sizeof(its)))
            LOG("wesker moves: the parasite %08X held %.0f cm from player 1 (%.0f from its place)", static_cast<unsigned>(h.unit),
                std::hypot(its[0] - me[0], its[2] - me[2]), std::hypot(its[0] - h.place[0], its[2] - h.place[2]));
    }
    const int counter = PlayerActionNamed(h.unit, "cEm10ActDmgCounterPlagaB");
    const bool asked = counter >= 0 && RequestEnemy(h.unit, static_cast<uint32_t>(counter));
    LOG("wesker moves: the parasite %08X let go at Leon's frame %.0f (%u ms, %s; player 1's action %X): its DmgCounterPlagaB %X %s",
        static_cast<unsigned>(h.unit), frame, static_cast<unsigned>(held), why, theirs, counter, asked ? "asked" : "refused");
    h = {};
}

void TickKnifeEscapeMove() {
    TickPlagaParried(actors::InGame() ? actors::Player(0) : 0);
    if (!g_knifeEscapePending.load()) return;
    constexpr int kKnifeEscape = CombatIndex("melee.free_leon_r_escape_knife");
    constexpr int kMendezEscape = CombatIndex("melee.free_leon_r_escape_knife_mendez");
    constexpr int kDogEscape = CombatIndex("melee.free_leon_r_escape_knife_dog");
    static_assert(kKnifeEscape >= 0 && kMendezEscape >= 0 && kDogEscape >= 0);
    const DWORD waited = GetTickCount() - g_knifeEscapeTick.load();
    if (waited < 40) return;
    const uintptr_t p = actors::InGame() ? actors::Player(0) : 0;
    uintptr_t holder = g_knifeEscapeHolder.load();
    bool alive = false;
    for (uintptr_t u : actors::Enemies()) alive = alive || u == holder;
    if (!alive) holder = 0;
    if (!p || waited > 1500) {
        g_knifeEscapePending = false;
        LOG("wesker moves: Leon's knife escape given up (%u ms after the release)", static_cast<unsigned>(waited));
        return;
    }
    float me[3]{}, hips[3]{}, at[3]{};
    if (holder && mem::SafeRead(reinterpret_cast<void*>(p + 0x30), me, sizeof(me))) {
        const float yaw = YawOf(p);
        const bool body = JointWorldById(holder, 0, hips) && std::hypot(hips[0] - me[0], hips[2] - me[2]) > 15.0f;
        const bool origin = !body && mem::SafeRead(reinterpret_cast<void*>(holder + 0x30), at, sizeof(at)) &&
                            std::hypot(at[0] - me[0], at[2] - me[2]) > 15.0f;
        g_facePoint[0] = body ? hips[0] : origin ? at[0] : me[0] + std::sin(yaw) * 100.0f;
        g_facePoint[1] = me[1];
        g_facePoint[2] = body ? hips[2] : origin ? at[2] : me[2] + std::cos(yaw) * 100.0f;
        g_faceOverride = true;
    }
    uint32_t its = 0;
    mem::Read(p + 0x10E0, its);
    // Against the Executioner or the axe man, Mendez's (Leon held up by the throat: his hips 2 m above his origin at its start): his origin
    // put on the grabber's ground if it is above it.
    const bool mendez = holder && ExecutionerLike(holder);
    // A licker's pounce or a dog's (user, 2026-11-14: "the dog's escape against the lickers and the dogs"): Leon's escape pinned on his
    // back by a dog, from Chris as he lies - his origin under his hips, turned so that his head is behind it as Leon's (hips -> head
    // 177 degrees from his root's front at its frame 0), whatever way the beast laid him.
    const char* holderClass = holder ? UnitClassName(holder) : nullptr;
    bool beast = holderClass && (std::strcmp(holderClass, "uEm32") == 0 || std::strcmp(holderClass, "uEm30") == 0 ||
                                 std::strcmp(holderClass, "uEm31") == 0);
    if (beast) {
        float hip[3]{}, head[3]{}, pos[3]{};
        // Lying only (his hips under 50 cm): held standing (a dog's bite?) he keeps the standing escape.
        if (JointWorldById(p, 0, hip) && JointWorldById(p, 4, head) && mem::SafeRead(reinterpret_cast<void*>(p + 0x30), pos, sizeof(pos)) &&
            std::hypot(head[0] - hip[0], head[2] - hip[2]) > 20.0f && hip[1] - pos[1] < 50.0f) {
            const float body = std::atan2(head[0] - hip[0], head[2] - hip[2]);
            const float yaw = body + 3.14159265f;
            const float place[3] = { hip[0], pos[1], hip[2] };
            mem::SafeWrite(reinterpret_cast<void*>(p + 0x30), place, sizeof(place));
            g_facePoint[0] = place[0] + std::sin(yaw) * 100.0f;
            g_facePoint[1] = place[1];
            g_facePoint[2] = place[2] + std::cos(yaw) * 100.0f;
            g_faceOverride = true;
            LOG("wesker moves: the dog's knife escape on the %s %08X: player 1 lying (hips %.0f cm up, %.0f cm from his origin), yaw %.0f deg",
                holderClass, static_cast<unsigned>(holder), hip[1] - pos[1], std::hypot(hip[0] - pos[0], hip[2] - pos[2]),
                yaw * 180.0f / 3.14159265f);
        } else {
            beast = false;
            static uintptr_t told = 0;  // once per hold (asked again every frame until it starts)
            if (told != holder) {
                told = holder;
                LOG("wesker moves: the %s %08X holds player 1 standing (or his body unread): no lying escape", holderClass,
                    static_cast<unsigned>(holder));
            }
        }
    }
    if (mendez) {
        float e[3]{}, pos[3]{}, hip[3]{};
        if (mem::SafeRead(reinterpret_cast<void*>(holder + 0x30), e, sizeof(e)) &&
            mem::SafeRead(reinterpret_cast<void*>(p + 0x30), pos, sizeof(pos))) {
            const bool hipKnown = JointWorldById(p, 0, hip);
            LOG("wesker moves: Mendez's escape: player 1 at y %.0f (hips %.0f), the grabber at y %.0f, %.0f cm apart", pos[1],
                hipKnown ? hip[1] : -1.0f, e[1], std::hypot(e[0] - pos[0], e[2] - pos[2]));
            if (pos[1] > e[1] + 5.0f && pos[1] < e[1] + 300.0f) {
                pos[1] = e[1];
                mem::SafeWrite(reinterpret_cast<void*>(p + 0x30), pos, sizeof(pos));
            }
        }
    }
    // A licker's tongue (Chris standing, not pinned): the partner's knife cut of the tongue (attack_knife_licker_tongue 0x3C).
    const bool tongue = !beast && holderClass && std::strcmp(holderClass, "uEm32") == 0;
    // RE9's axe on a Majini (user, 2026-11-19: "the axe grab escape instead of the knife's if an axe is equipped or in hand"): its two escapes
    // in turn, the zombie pushed away.
    const uint16_t heldItem = PlayerHeldItem(p);
    const bool axe = !tongue && !beast && !mendez && holder && IsMajiniEnemy(holder) && PairSlotLoaded(146) &&
                     (IsKnifeItem(heldItem) ? IsRe9Axe(heldItem) : IsRe9Axe(KnifeSlotItem(0)));
    const int axeEscape = axe ? CombatIndex(AxeEscapeKills(holder) ? "melee.free_re9_axe_escape_b" : "melee.free_re9_axe_escape_a") : -1;
    const bool started = tongue ? PlayKnifeTongueEscape()
                                : StartCombatMove(axe ? axeEscape : mendez ? kMendezEscape : beast ? kDogEscape : kKnifeEscape, holder, true);
    g_faceOverride = false;
    if (started) {
        g_knifeEscapePending = false;
        LOG("wesker moves: Leon's knife escape%s started on %08X, %u ms after the release (player 1's action %X)",
            axe ? " (RE9's axe's)" : mendez ? " (Mendez's)" : beast ? " (the dog's)" : tongue ? " (the partner's tongue cut 0x3C)" : "", static_cast<unsigned>(holder),
            static_cast<unsigned>(waited), its);
    } else if (!g_knifeEscapeFailed) {
        g_knifeEscapeFailed = true;
        LOG("wesker moves: Leon's knife escape refused (player 1's action %X): asked again", its);
    }
}

// ---- Leon's perfect parry cancelled by the melee prompt (user, 2026-11-12: "pressing the melee prompt the parry allows should cancel its
// animation: it is very long, and in RE4 Remake you cancel its end by attacking the enemy with the prompt"). The game shows no prompt while
// player 1 is in the trainer's carrier (logged: the parried Majini's arm hit prompts opened at the parry, the press came after the parry's
// end): the attack key or the action keys (game buttons 0x0F / 0x10) pressed from kParryCancelFrom of its motion (a press before it kept
// until then) cut it (player 1 back to free, its end done by TickCombat's own), then the melee prompt is pressed as soon as it shows (1 s).
constexpr float kParryCancelFrom = 0.30f;
bool g_parryCancelPrev = true;   // render thread: the keys held at the last frame (true at first: no press carried in)
DWORD g_parryCancelPress = 0;    // a press during the parry, not yet in its window
DWORD g_parryPromptUntil = 0;    // after the cut: the prompt's press pending until then

bool ParryCancelKeysHeld() {
    const int pad = Player1Pad();
    return Re6MeleeFireHeld() || GameButtonHeld(0x0F, pad) || GameButtonHeld(0x10, pad) || GameButtonHeld(0x0F, -1) ||
           GameButtonHeld(0x10, -1);
}

void TickPerfectParryCancel(uintptr_t p, float part) {
    const bool held = ParryCancelKeysHeld();
    const DWORD now = GetTickCount();
    if (held && !g_parryCancelPrev) g_parryCancelPress = now ? now : 1;
    g_parryCancelPrev = held;
    if (!g_parryCancelPress || part < kParryCancelFrom) return;
    if (static_cast<int32_t>(now - g_parryCancelPress) > 1000) {
        g_parryCancelPress = 0;
        return;
    }
    g_parryCancelPress = 0;
    g_parryPromptUntil = now + 1000;
    const bool asked = RequestPlayer(p, 0x00);
    LOG("wesker moves: the perfect parry cut at %.0f %% by a press (%s), its melee prompt pressed once shown", part * 100.0f,
        asked ? "asked" : "refused");
}

// Leon's perfect knife parry cut by the aim or a move (user, 2026-11-17: "make the knife counter's animation cancellable by aiming, as the
// shell-by-shell reload"; then "not RE6's counter, only RE4's perfect knife parry; the aim from 15 %, and RE6's moves from 15 % too: Chris
// strafes as if he aimed during the counter"): from kAimCancelFrom of it a new press of the aim or the knife aim (keyboard or pad), or a
// direction held, cuts it as the parry's prompt cut does (player 1 back to free, its end by TickCombat's own: the knife put away, his
// weapon back) - the aim still held taken by the game at once, the move by RE6's locomotion.
// The knife repair's sharpening too (user, 2026-11-17: "it must be possible to interrupt the sharpening with the aim, a dodge, an attack"),
// from its start: CutKnifeRepair (the repair counted only past the blade's rubbing, knife_icon.cpp).
constexpr float kAimCancelFrom = 0.15f;
constexpr const char* kKnifeRepairId = "melee.free_knife_repair_anim";
bool AimCancelMove(const char* id) { return std::strcmp(id, kPerfectParryId) == 0 || std::strcmp(id, kKnifeRepairId) == 0; }
bool g_aimCancelPrev = true;  // render thread: an aim held at the last frame (true at first: no press carried in)
void TickAimCancel(uintptr_t p, float part) {
    // A new move: an aim held from before it is no press (the repair asked from the knife aim, its key still held).
    static DWORD seenStart = 0;
    if (seenStart != g_active.start) {
        seenStart = g_active.start;
        g_aimCancelPrev = true;
    }
    const bool repair = g_active.move && std::strcmp(g_active.move->id, kKnifeRepairId) == 0;
    const int pad = Player1Pad();
    const bool held = Player1AimHeld(true) || RealKnifeAimHeld();  // the pad's aim too (its held mask)
    (void)pad;
    const bool press = held && !g_aimCancelPrev;
    g_aimCancelPrev = held;
    static DWORD cutStart = 0;  // once per move (it may still show a frame or two after the cut)
    if (!press || part < (repair ? 0.0f : kAimCancelFrom) || cutStart == g_active.start) return;
    cutStart = g_active.start;
    if (repair) {
        CutKnifeRepair("the aim");  // the aim still held taken by the game at once
        return;
    }
    const bool asked = RequestPlayer(p, 0x00);
    LOG("wesker moves: %s cut at %.0f %% by the aim (%s)", g_active.move ? g_active.move->name : "?", part * 100.0f, asked ? "asked" : "refused");
}

// After the cut: the prompt pressed as soon as the game shows it.
void TickParryPromptPress() {
    if (!g_parryPromptUntil) return;
    if (static_cast<int32_t>(GetTickCount() - g_parryPromptUntil) > 0) {
        g_parryPromptUntil = 0;
        LOG("wesker moves: no melee prompt after the perfect parry's cut");
        return;
    }
    if (!Re6MeleePromptShown()) return;
    g_parryPromptUntil = 0;
    LOG("wesker moves: the melee prompt after the perfect parry's cut %s", PressShownMeleePrompt() ? "pressed" : "not pressed");
}

// The dog escape on a dog handed to the game's own release at Leon's knife out (user, 2026-11-16: "as soon as Chris pulls the knife out he
// plays the native release and the dog the native reaction: the dog thrown, and the time it takes him to get up looks more natural").
// Recorded natively (scratchpad dog_release_rec.py): the dog's 0x2C (motion 0x5D, 180 frames) and Chris's em3001 F0D (180 frames) from the
// same origin, the dog turned half round. At Leon's frame 93 (his hand's pull out of the neck): the dog's pair ended, the dog put on his
// origin turned half round and given 0x5D through its Dmg (the forced motion), his bank F given em3001 and its F0D played as a move.
constexpr float kDogKnifeOutFrame = 93.0f;
void* g_dogReleaseList = nullptr;
// The dog kept on his origin, turned half round, over the release's first moments (user, 2026-11-16: "well thrown now, but shifted to the
// left by 30 cm at least in the native part": placed before his move started, which moves / turns him at its start).
uintptr_t g_dogKickUnit = 0;
ULONGLONG g_dogKickSince = 0;
// Slid from where its pair left it onto his origin over the cross-fade (kDogSlideMs), not put there at once.
float g_dogKickFrom[3] = {};
float g_dogKickFromYaw = 0.0f;
constexpr ULONGLONG kDogSlideMs = 400;
// The release's cross-fade lengthened in the layer itself (recorded 2026-11-16, scratchpad blend_rec.py: the blend asked through the
// SetMotion hook was overwritten by another call - Chris's F0D faded over 6 frames, the dog's 0x5D over 10: "still a snap"). Layer 0's
// record (+0x380): its blend's length +0x0C and what is left of it +0x10 (the model's SetMotion VA 0x59E880 stores its blend there),
// lengthened to kReleaseFadeFrames once each while it runs.
constexpr float kReleaseFadeFrames = 15.0f;
bool g_dogKickFadedP = false, g_dogKickFadedDog = false;

void LengthenReleaseFade(uintptr_t unit, uint32_t want, bool& done) {
    if (done || !unit) return;
    const uintptr_t record = unit + 0x380;
    uint32_t motion = 0;
    float length = 0.0f, left = 0.0f;
    if (!mem::Read(record + 4, motion) || (motion & 0xFFFF) != want || !mem::Read(record + 0x0C, length) || !mem::Read(record + 0x10, left) ||
        length <= 0.0f || left <= 0.0f)
        return;
    done = true;
    if (length >= kReleaseFadeFrames) return;
    mem::Write(record + 0x0C, kReleaseFadeFrames);
    mem::Write(record + 0x10, left + (kReleaseFadeFrames - length));
    LOG("wesker moves: the release's fade of %08X (motion %X) lengthened from %.0f to %.0f frames", static_cast<unsigned>(unit), want, length,
        kReleaseFadeFrames);
}
// His body kept as the knife escape left it (user, 2026-11-16: "Chris turns and faces the wrong way in the native part compared with the
// knife's"): his hips -> head direction and his hips at the knife out; once the release's pose is on (its F0D past its first frame), he is
// turned about his hips by what that direction moved, his origin with him (the dog, held on his origin, follows).
float g_dogKickBodyYaw = 0.0f;
float g_dogKickHips[3] = {};
bool g_dogKickBodyKnown = false, g_dogKickAligned = false;

bool BodyYaw(uintptr_t p, float& yaw, float (&hips)[3]) {
    float head[3]{};
    if (!JointWorldById(p, 0, hips) || !JointWorldById(p, 4, head) || std::hypot(head[0] - hips[0], head[2] - hips[2]) < 10.0f) return false;
    yaw = std::atan2(head[0] - hips[0], head[2] - hips[2]);
    return true;
}

void AlignReleaseBody(uintptr_t p) {
    uint32_t motion = 0;
    float frame = 0.0f, now = 0.0f, hips[3]{}, origin[3]{};
    if (!mem::Read(p + 0x384, motion) || (motion & 0xFFFF) != 0xF0D || !mem::Read(p + 0x398, frame) || frame < 0.5f || !BodyYaw(p, now, hips) ||
        !mem::SafeRead(reinterpret_cast<void*>(p + 0x30), origin, sizeof(origin)))
        return;
    g_dogKickAligned = true;
    float delta = g_dogKickBodyYaw - now;
    while (delta > 3.14159265f) delta -= 6.2831853f;
    while (delta < -3.14159265f) delta += 6.2831853f;
    // His origin turned about his hips by delta, then moved so that his hips stay where the knife escape left them.
    const float ox = origin[0] - hips[0], oz = origin[2] - hips[2];
    const float c = std::cos(delta), sn = std::sin(delta);
    const float place[3] = { g_dogKickHips[0] + ox * c + oz * sn, origin[1], g_dogKickHips[2] - ox * sn + oz * c };
    mem::SafeWrite(reinterpret_cast<void*>(p + 0x30), place, sizeof(place));
    const float yaw = YawOf(p) + delta;
    const float quat[4] = { 0.0f, std::sin(yaw * 0.5f), 0.0f, std::cos(yaw * 0.5f) };
    mem::SafeWrite(reinterpret_cast<void*>(p + 0x40), quat, sizeof(quat));
    LOG("wesker moves: his release's body turned %.0f deg back to the knife escape's, his hips %.0f cm back", delta * 57.29578f,
        std::hypot(hips[0] - g_dogKickHips[0], hips[2] - g_dogKickHips[2]));
}

void HoldDogOnPlayer(uintptr_t p, uintptr_t dog) {
    float me[3]{};
    if (!mem::SafeRead(reinterpret_cast<void*>(p + 0x30), me, sizeof(me))) return;
    const float t = std::clamp(static_cast<float>(GetTickCount64() - g_dogKickSince) / static_cast<float>(kDogSlideMs), 0.0f, 1.0f);
    const float place[3] = { g_dogKickFrom[0] + (me[0] - g_dogKickFrom[0]) * t, me[1], g_dogKickFrom[2] + (me[2] - g_dogKickFrom[2]) * t };
    PlaceUnit(dog, place);
    float turn = YawOf(p) + 3.14159265f - g_dogKickFromYaw;
    while (turn > 3.14159265f) turn -= 6.2831853f;
    while (turn < -3.14159265f) turn += 6.2831853f;
    const float yaw = g_dogKickFromYaw + turn * t;
    const float quat[4] = { 0.0f, std::sin(yaw * 0.5f), 0.0f, std::cos(yaw * 0.5f) };
    mem::SafeWrite(reinterpret_cast<void*>(dog + 0x40), quat, sizeof(quat));
}

}  // namespace

// swaps.cpp's SetMotion hook: the release's two motions cross-faded in (user, 2026-11-16: "blend the two animations: in the knife one the
// dog goes up quite high as Chris pushes it with his hands, the kick starts with the dog against Chris: it snaps"): the dog's 0x5D and
// Chris's F0D over kReleaseBlend frames within 0.4 s of the knife out.
void DogReleaseBlend(uintptr_t unit, uint32_t layer, uint32_t motion, uint32_t& blend) {
    constexpr float kReleaseBlend = 12.0f;
    if (layer != 0 || !unit || !g_dogKickSince || GetTickCount64() - g_dogKickSince > 400) return;
    const uint32_t m = motion & 0xFFFF;
    if (!((unit == g_dogKickUnit && m == 0x5D) || (unit == actors::Player(0) && m == 0xF0D))) return;
    std::memcpy(&blend, &kReleaseBlend, sizeof(blend));
    LOG("wesker moves: the release's motion %X of %08X cross-faded over %.0f frames", m, static_cast<unsigned>(unit), kReleaseBlend);
}

namespace {

void TickDogKnifeOut() {
    constexpr int kDogEscapeMove = CombatIndex("melee.free_leon_r_escape_knife_dog");
    constexpr int kDogKickMove = CombatIndex("melee.free_dog_release_kick");
    static_assert(kDogEscapeMove >= 0 && kDogKickMove >= 0);
    const uintptr_t p = actors::InGame() ? actors::Player(0) : 0;
    if (p && g_dogKickUnit) {
        bool alive = false;
        for (uintptr_t u : actors::Enemies()) alive = alive || u == g_dogKickUnit;
        const ULONGLONG held = GetTickCount64() - g_dogKickSince;
        // His body's alignment off since the cross-fade (it measured a half-blended pose): the blend carries his 40 cm.
        constexpr bool kAlignReleaseBody = false;
        if (kAlignReleaseBody && alive && g_dogKickBodyKnown && !g_dogKickAligned && held < 400) AlignReleaseBody(p);
        if (!alive || held > kDogSlideMs + 50) {
            float me[3]{}, its[3]{};
            if (alive && mem::SafeRead(reinterpret_cast<void*>(p + 0x30), me, sizeof(me)) &&
                mem::SafeRead(reinterpret_cast<void*>(g_dogKickUnit + 0x30), its, sizeof(its)))
                LOG("wesker moves: the dog %08X let go on its release, %.0f cm from his origin", static_cast<unsigned>(g_dogKickUnit),
                    std::hypot(its[0] - me[0], its[2] - me[2]));
            g_dogKickUnit = 0;
        } else {
            HoldDogOnPlayer(p, g_dogKickUnit);
            LengthenReleaseFade(p, 0xF0D, g_dogKickFadedP);
            LengthenReleaseFade(g_dogKickUnit, 0x5D, g_dogKickFadedDog);
        }
    }
    if (!p || g_active.move != &kCombat[kDogEscapeMove] || g_active.kicked || !PlayerInWeskerMove(p)) return;
    const uintptr_t dog = g_puppet.load();
    if (!dog || g_puppetClass.load() != &g_dogPuppet || !IsDogUnit(dog)) return;
    float frame = 0.0f;
    if (!mem::Read(p + 0x398, frame) || frame < kDogKnifeOutFrame) return;
    g_active.kicked = true;
    if (!g_dogReleaseList) g_dogReleaseList = LoadList("uEm30", "pawn\\em\\em30\\motion\\em3001");
    if (!g_dogReleaseList || !SetBank(p, g_dogReleaseList, 0xF)) {
        LOG("wesker moves: the dog's release list not loaded: Leon's escape goes on");
        return;
    }
    // The dog: out of its pair, on his origin turned half round, its native reaction.
    UnmirrorPairVictim();
    g_pairLock.unit = 0;
    g_pairVictim = 0;
    g_standingPair = 0;
    EndPuppet(dog, "the game's release at the knife out");
    ReleaseThrown(true);
    // Where its pair left it (slid onto his origin over the cross-fade: HoldDogOnPlayer).
    mem::SafeRead(reinterpret_cast<void*>(dog + 0x30), g_dogKickFrom, sizeof(g_dogKickFrom));
    g_dogKickFromYaw = YawOf(dog);
    const DWORD now = GetTickCount();
    // Its own release action (cEm30ActNeckBiteMissTH 0x2C, the one the game asks when one gets free: it plays 0x5D and ends by itself). Its
    // motion forced into DmgZuri first (user, 2026-11-16: "the dog drifts away in the second phase, stuck in its flight animation, it
    // crossed the whole map": DmgZuri slides it on and never ends that flight).
    const int miss = PlayerActionNamed(dog, "cEm30ActNeckBiteMissTH");
    bool asked = miss >= 0 && RequestEnemy(dog, static_cast<uint32_t>(miss));
    // Its own pace afterwards: nothing forced on it during its reaction (6 s) and 2.5 s more.
    g_escapeCooldownSince = now + 6000;
    g_escapeCooldownUnit = dog;
    g_dogKickBodyKnown = BodyYaw(p, g_dogKickBodyYaw, g_dogKickHips);
    g_dogKickAligned = false;
    g_dogKickUnit = dog;
    g_dogKickSince = GetTickCount64();
    float before[3]{}, after[3]{};
    const float yawBefore = YawOf(p);
    mem::SafeRead(reinterpret_cast<void*>(p + 0x30), before, sizeof(before));
    // No target: turned towards the dog put on his own origin, his facing was any (user, 2026-11-16: "sometimes the dog is thrown the
    // opposite way to Chris's kick"); he keeps the knife escape's.
    const bool played = StartCombatMove(kDogKickMove, 0, true);
    mem::SafeRead(reinterpret_cast<void*>(p + 0x30), after, sizeof(after));
    LOG("wesker moves: his release's start moved him %.0f cm and turned him %.0f deg", std::hypot(after[0] - before[0], after[2] - before[2]),
        (YawOf(p) - yawBefore) * 57.29578f);
    g_dogKickUnit = dog;
    g_dogKickSince = GetTickCount64();
    g_dogKickFadedP = g_dogKickFadedDog = false;
    HoldDogOnPlayer(p, dog);
    LOG("wesker moves: the dog escape at its knife out (frame %.0f): the dog %08X's NeckBiteMissTH %X %s, Chris's release F0D %s", frame,
        static_cast<unsigned>(dog), miss, asked ? "asked" : "refused", played ? "played" : "refused");
}

void TickCombat() {
    if (const DWORD since = g_restoreCheck; since) {
        const int32_t signedAge = static_cast<int32_t>(GetTickCount() - since);  // its tick | 1 can be 1 ms ahead
        const DWORD age = signedAge < 0 ? 0 : static_cast<DWORD>(signedAge);
        if (age < 1500) {  // the first cell drawn by the game: the item given back again at once
            const uintptr_t pl = actors::InGame() ? actors::Player(0) : 0;
            uint32_t action = 0;
            // ammunition (id 0x02xx) drawn in place of another item given back: that item again
            const uint32_t heldNow = pl ? PlayerHeldGrid(pl) : 0xFF;
            const uint16_t heldItem = pl ? PlayerHeldItem(pl) : 0;
            if (pl && g_restoreCheckGrid <= 8 && heldNow != g_restoreCheckGrid && heldNow <= 8 && (heldItem >> 8) == 2 &&
                mem::Read(pl + 0x10E0, action)) {
                const bool again = EquipPlayerGrid(pl, g_restoreCheckGrid);
                LOG("wesker moves: ammunition %04X of cell %u drawn %u ms after the move (action %X): the item of cell %u in hand again (%s)",
                    heldItem, heldNow, age, action, g_restoreCheckGrid, again ? "ok" : "failed");
            }
        }
        if ((age >= 400 && !g_restoreChecked) || age >= 1500) {
            const uintptr_t pl = actors::InGame() ? actors::Player(0) : 0;
            uint32_t action = 0;
            if (pl) mem::Read(pl + 0x10E0, action);
            const uint16_t held = pl ? PlayerHeldItem(pl) : 0;
            const uint32_t heldGrid = pl ? PlayerHeldGrid(pl) : 0xFF;
            LOG("wesker moves: %u ms after the weapon of cell %u was given back: item %04X of cell %u in hand (action %X)", age,
                g_restoreCheckGrid, held, heldGrid, action);
            if (age >= 1500) g_restoreCheck = 0, g_restoreChecked = false;
            else g_restoreChecked = true;
        }
    }
    TickParryPromptPress();
    TickLeonAltSlash();
    TickThrownBody(actors::InGame() ? actors::Player(0) : 0);
    TickParryCut();
    TickStolenDrop();
    TickRe6Ground();
    TickSlideBlow(actors::InGame() ? actors::Player(0) : 0);
    TickRe6Melee(actors::InGame() ? actors::Player(0) : 0);
    TickRe6Camera(actors::InGame() ? actors::Player(0) : 0);
    TickCaught();
    TickNeckBreak();
    TickJillVictim();
    TickDrivenPuppet();
    TickKneel();
    TickThrown();
    if (const uintptr_t p1 = actors::InGame() ? actors::Player(0) : 0) {
        const bool riposte = PlayerInWeskerMove(p1) && GuardRiposteActive(p1);
        if (riposte) GunBackFromKnife(p1);
        // Only the guard is sped up: the counter plays at the character's speed (user, 2026-10-23).
        SpeedGuard(p1, riposte && g_riposteMotion.load() == ((static_cast<uint32_t>(kWeskerBank) << 8) | 0x74));
        if (!GuardRiposteActive(p1)) g_counterTarget = 0;  // not before the counter's action has started
        uint32_t motion = 0;
        float frame = 0;
        const uint32_t counter = CounterMotion(g_counterVariant.load());
        const bool countering = riposte && g_riposteMotion.load() == counter && mem::Read(p1 + 0x384, motion) &&
                                (motion & 0xFFFF) == counter;
        if (countering) mem::Read(p1 + 0x398, frame);
        // After the counter (user, 2026-11-10: "at the end of Chris's counter he slides to his right: keep him in place"): its last pose
        // has the hip off his origin and the game's idle blends the hip back over it - the hip stays held where the counter left it while
        // he stands (action 0) for kCounterSettleMs, his origin moved under it meanwhile.
        constexpr ULONGLONG kCounterSettleMs = 500;
        static ULONGLONG settleUntil = 0;
        static bool wasCountering = false;
        uint32_t action = 0;
        mem::Read(p1 + 0x10E0, action);
        const ULONGLONG now = GetTickCount64();
        if (countering) {
            settleUntil = now + kCounterSettleMs;
        } else if (wasCountering) {
            float hip[3]{}, at[3]{};
            if (ReadHip(p1, hip) && mem::SafeRead(reinterpret_cast<void*>(p1 + 0x30), at, sizeof(at)))
                LOG("wesker moves: counter over, its hip %.0f cm off its origin: held there while he stands", std::hypot(hip[0] - at[0], hip[2] - at[2]));
        }
        wasCountering = countering;
        const bool settling = !countering && now < settleUntil && action == 0x00;
        HoldCounterSpot(p1, countering || settling, countering ? frame : 1000.0f, countering ? g_counterTarget.load() : 0);
        if (countering) TickCounterBlow(p1, frame);
        if (!riposte) g_counterPunchDue = false;
    }
    if (g_throwNearest.exchange(false) && static_cast<int32_t>(GetTickCount() - g_throwRiposteTick.load()) < 300)
        LOG("wesker moves: melee swap throw %s", StartCombatMove(kThrowMove) ? "started" : "failed");
    if (const int requested = g_moveRequest.exchange(-1); requested >= 0) {
        const bool fresh = static_cast<int32_t>(GetTickCount() - g_moveRequestTick.load()) < 300;
        const uintptr_t target = g_moveRequestTarget.load();
        // "Utiliser les back-up" (melee_tuning.cpp): its back-up on an enemy that refuses it.
        const std::string backup = fresh ? BackupFor(kCombat[requested].id, target ? target : NearestTarget()) : std::string();
        const bool chained = g_moveRequestChained.exchange(false);
        g_spendThisStart = g_moveRequestSpend.exchange(false) && backup.empty();
        const bool started = fresh && (backup.empty() ? StartCombatMove(requested, target, chained) : RunBackup(backup));
        g_spendThisStart = false;
        LOG("wesker moves: %s requested on %08X %s", kCombat[requested].name, static_cast<unsigned>(target),
            started ? "started" : "failed");
    }
    TickKnifeEscapeMove();
    TickDogKnifeOut();
    TickLeapZombies();
    if (const uintptr_t held = g_backEscape.load()) {
        constexpr int kBackA = CombatIndex("melee.free_leon_r_escape_back"), kBackB = CombatIndex("melee.free_leon_r_escape_back_b");
        static_assert(kBackA >= 0 && kBackB >= 0);
        const DWORD waited = GetTickCount() - g_backEscapeTick.load();
        uint32_t its = 0;
        if (waited > 800) {
            g_backEscape = 0;
            LOG("wesker moves: Leon's back escape on %08X given up (its fall not seen)", static_cast<unsigned>(held));
        } else if (waited >= 40 && mem::Read(held + 0x10E0, its) && its == 0x9C) {
            g_backEscape = 0;
            int choice = g_re4rBackEscape.load(std::memory_order_relaxed);
            if (choice == 3) choice = 1 + static_cast<int>((GetTickCount() / 7) % 2);
            const int k = choice == 2 ? kBackB : kBackA;
            const uintptr_t p1 = actors::InGame() ? actors::Player(0) : 0;
            float me[3]{};
            if (p1 && mem::SafeRead(reinterpret_cast<void*>(p1 + 0x30), me, sizeof(me))) {  // his own way kept (the Majini behind him)
                const float yaw = YawOf(p1);
                g_facePoint[0] = me[0] + std::sin(yaw) * 100.0f;
                g_facePoint[1] = me[1];
                g_facePoint[2] = me[2] + std::cos(yaw) * 100.0f;
                g_faceOverride = true;
            }
            const bool started = StartCombatMove(k, held, true);
            g_faceOverride = false;
            LOG("wesker moves: %s on %08X %s %u ms into its fall", kCombat[k].name, static_cast<unsigned>(held),
                started ? "started" : "failed (the game's escape goes on)", static_cast<unsigned>(waited));
        }
    }
    if (const uintptr_t pushed = g_frontEscape.load()) {
        constexpr int kLeonFrontEscape = CombatIndex("melee.free_leon_escape_front");
        static_assert(kLeonFrontEscape >= 0);
        const DWORD waited = GetTickCount() - g_frontEscapeTick.load();
        uint32_t its = 0;
        if (waited > 800) {
            g_frontEscape = 0;
            LOG("wesker moves: Leon's front escape on %08X given up (its push-off not seen)", static_cast<unsigned>(pushed));
        } else if (waited >= 40 && mem::Read(pushed + 0x10E0, its) && its == 0x9A) {
            g_frontEscape = 0;
            const bool started = StartCombatMove(kLeonFrontEscape, pushed, true);
            LOG("wesker moves: Leon's front escape on %08X %s %u ms into its push-off", static_cast<unsigned>(pushed),
                started ? "started" : "failed (the game's push-off goes on)", static_cast<unsigned>(waited));
        }
    }
    if (const uintptr_t escaped = g_escapeThrow.load()) {
        const uintptr_t p1 = actors::InGame() ? actors::Player(0) : 0;
        uint32_t its = 0;
        if (!p1 || static_cast<int32_t>(GetTickCount() - g_escapeThrowTick.load()) > 2000) {
            g_escapeThrow = 0;
            LOG("wesker moves: back escape throw on %08X given up (player 1 still held)", static_cast<unsigned>(escaped));
        } else if (mem::Read(p1 + 0x10E0, its) && its != 0x80000000) {
            g_escapeThrow = 0;
            // Chris turned to face it first (user, 2026-11-12: "Chris stays facing ahead and the enemy goes over him, the wrong way:
            // Chris should face the enemy before throwing it"): towards its hips, behind him; the holder's origin is his own, so a
            // half-turn when its hips are on him.
            float me[3]{}, hips[3]{};
            if (mem::SafeRead(reinterpret_cast<void*>(p1 + 0x30), me, sizeof(me))) {
                const bool body = JointWorldById(escaped, 0, hips) && std::hypot(hips[0] - me[0], hips[2] - me[2]) > 15.0f;
                const float yaw = YawOf(p1);
                g_facePoint[0] = body ? hips[0] : me[0] - std::sin(yaw) * 100.0f;
                g_facePoint[1] = me[1];
                g_facePoint[2] = body ? hips[2] : me[2] - std::cos(yaw) * 100.0f;
                g_faceOverride = true;
            }
            const bool started = StartCombatMove(kThrowMove, escaped, true);
            g_faceOverride = false;
            LOG("wesker moves: back escape throw on %08X %s (player 1's action %X), turned to face it", static_cast<unsigned>(escaped),
                started ? "started" : "failed", its);
        }
    }
    if (const uintptr_t riposte = g_throwRiposte.exchange(0)) {
        const bool fresh = static_cast<int32_t>(GetTickCount() - g_throwRiposteTick.load()) < 300;
        // "Utiliser les back-up" (melee_tuning.cpp; user, 2026-10-31: the parries' throw ignored it, manual or
        // automatic): the throw's back-up on an enemy that refuses it.
        const std::string backup = fresh ? BackupFor(kCombat[kThrowMove].id, riposte) : std::string();
        const bool thrown = fresh && (backup.empty() ? StartCombatMove(kThrowMove, riposte) : RunBackup(backup));
        LOG("wesker moves: throw parry on %08X %s", static_cast<unsigned>(riposte), thrown ? "started" : "failed");
    }
    if (!g_active.move) return;
    const uintptr_t p = actors::InGame() ? actors::Player(0) : 0;
    const DWORD now = GetTickCount();
    uint32_t motion = 0;
    float frame = 0, length = 0;
    if (!p || !mem::Read(p + 0x384, motion)) {
        if (g_stolenFrom) {  // no player 1 any more (a load): the weapon left to its Majini, nothing called on it
            SetStolenWeapon(0, 0, 0);
            g_stolenHand = 0;
            g_stolenFrom = 0;
        }
        StopMoveFlames();
        g_active = {};
        g_invulnerable = false;
        return;
    }
    motion &= 0xFFFF;
    if (g_active.move->bank == kRe6MeleeBank && !ReverseGripMove(g_active.move->id) && WeaponJointFor(g_active.move->index)) {
        uintptr_t held = 0;  // its weapon held as RE6's weapon joint holds it (player.cpp)
        mem::Read(p + 0x2634, held);
        SetWeaponJointUnit(held, g_active.move->index);
    }
    if (HidesWeaponMove(g_active.move->id)) HideMoveWeapon(p);
    TickStolenWeapon(p);
    if (g_flipPlayerMirror.load(std::memory_order_relaxed) && motion == (g_active.motion & 0xFFFF)) {
        uint16_t mode = 0;  // his layer 0's mirror bit as the pair's (g_flipPlayerMirror)
        const bool want = g_pairMirror.load(std::memory_order_relaxed);
        if (mem::Read(p + 0x38A, mode) && ((mode & 0x100) != 0) != want)
            mem::Write<uint16_t>(p + 0x38A, static_cast<uint16_t>(want ? (mode | 0x100) : (mode & ~0x100)));
    }
    float gripFrame = 0.0f;  // RE4 Remake's back finishers: over their frames only (Re4rReverseGripAt)
    const bool decapGrip = Re4rDecapMove(g_active.move->id) && mem::Read(p + 0x398, gripFrame);
    if (ReverseGripMove(g_active.move->id) || (decapGrip && Re4rReverseGripAt(g_active.move->id, gripFrame))) {
        uintptr_t held = 0;  // the knife in hand reversed while the move plays (the knife drawn may take a frame)
        mem::Read(p + 0x2634, held);
        SetReverseGrip(IsKnifeItem(PlayerHeldItem(p)) ? held : 0);
    } else if (decapGrip) {
        SetReverseGrip(0);
    }
    if (motion == g_active.motion) {
        if (!g_active.seen) {  // research (left-handed mirror): the mode the layer plays it with
            uint16_t mode = 0;
            mem::Read(p + 0x38A, mode);
            LOG("mirror research: %s plays %X with mode %X (bank of the list %X)", g_active.move->name, motion, mode, g_active.move->bank);
        }
        g_active.seen = true;
    } else if (g_active.seen || now - g_active.start > 1500) {
        SetReverseGrip(0);
        SetWeaponJointUnit(0, -1);
        ShowMoveWeapon(p);
        EndStolenWeapon();
        g_flipPlayerMirror = false;
        LOG("wesker moves: %s over (%d hit)", g_active.move->name, g_active.hits);
        // Cut before it could strike (user, 2026-11-15: "if an action does not happen it must not cost stamina" - an RE6 series' first blow
        // cut 50 ms in by a stun rod's hit, the stamina gone): its payment given back - no hit and its window never reached (a move without
        // one, a dodge: under 10 % of it played).
        if (g_active.paid && g_active.hits == 0) {
            const CombatMove& m = *g_active.move;
            const bool unplayed = m.from <= m.to ? g_active.reached < m.from : g_active.reached < 0.10f;
            if (unplayed && StaminaRefund(g_active.paid))
                LOG("wesker moves: %s cut at %.0f %% before its blow: its stamina given back", m.name, g_active.reached * 100.0f);
        }
        // Its knife put away, the weapon back - only when the move drew it (a swap, the free melee); with the knife already out (the
        // counter / Leg Back replaced, user: "the animation must not draw the knife") it stays.
        if (KnifeInHandMove(g_active.move->id) && g_knifeDrawnForMove && g_knifePreviousGrid != 0xFF) {
            const bool back = EquipPlayerGrid(p, g_knifePreviousGrid);
            LOG("wesker moves: the knife put away, the weapon of cell %u in hand again (%s)", g_knifePreviousGrid, back ? "ok" : "failed");
            // The game's own knife put-away (action 0x24, entered as the move's carrier ended with the knife in hand) draws another item at
            // its end (user, 2026-11-19: "the handgun ammunition comes out again"): cut, the item given back being in hand already.
            uint32_t endAction = 0;
            if (back && mem::Read(p + 0x10E0, endAction) && endAction == 0x24) {
                RequestPlayer(p, 0x00);
                LOG("wesker moves: the game's knife put-away (0x24) cut: the item of cell %u stays in hand", g_knifePreviousGrid);
            }
            // Research (user, 2026-11-19: "after a finisher Chris always draws the item of slot 1 instead of his weapon"): what is in hand
            // 0.4 s and 1.5 s later (TickCombat).
            g_restoreCheck = GetTickCount() | 1;
            g_restoreCheckGrid = g_knifePreviousGrid;
        }
        g_knifeDrawnForMove = false;
        StopMoveFlames();
        g_active = {};
        g_invulnerable = false;
        return;
    }
    if (!g_active.seen || !mem::Read(p + 0x398, frame) || !mem::Read(p + 0x39C, length) || length <= 0) return;
    const float part = frame / length;
    if (motion == (g_active.motion & 0xFFFF)) g_active.reached = std::max(g_active.reached, part);
    const CombatMove& active = *g_active.move;
    if (std::strcmp(active.id, kPerfectParryId) == 0) TickPerfectParryCancel(p, part);
    else g_parryCancelPrev = true;
    if (AimCancelMove(active.id)) TickAimCancel(p, part);
    else g_aimCancelPrev = true;
    TickMoveFlames(p, active, part);
    // Jill's leap: the catch from 20 % of it on its target within 3 m (brought to him, as the native one brings Chris),
    // else on the first enemy within 1.3 m in front.
    if (&active == &kCombat[kThrow2Move] && part >= 0.20f) {
        float pos[3]{};
        if (mem::SafeRead(reinterpret_cast<void*>(p + 0x30), pos, sizeof(pos))) {
            auto reach = [&](uintptr_t e, float within, bool front) {
                float ep[3]{};
                int16_t health = 0;
                if (!e || !mem::Read(e + 0x1364, health) || health <= 0 || !mem::SafeRead(reinterpret_cast<void*>(e + 0x30), ep, sizeof(ep)))
                    return false;
                const auto enemies = actors::Enemies();
                if (std::find(enemies.begin(), enemies.end(), e) == enemies.end()) return false;
                const float dx = ep[0] - pos[0], dz = ep[2] - pos[2];
                return dx * dx + dz * dz <= within * within && std::fabs(ep[1] - pos[1]) <= kHeight &&
                       (!front || std::fabs(Wrap(std::atan2(dx, dz) - YawOf(p))) <= 1.2f);
            };
            uintptr_t caught = reach(g_leapTarget, 300.0f, false) ? g_leapTarget : 0;
            if (!caught)
                for (uintptr_t e : actors::Enemies())
                    if (reach(e, 130.0f, true)) {
                        caught = e;
                        break;
                    }
            if (caught) {
                g_leapTarget = 0;
                LOG("wesker moves: Jill's leap on %08X at frame %.0f: her catch %s", static_cast<unsigned>(caught), frame,
                    StartCombatMove(kThrow2Catch, caught, true) ? "started" : "failed");
                return;
            }
        }
    }

    // A dive with the aim held: under the aim from the moment its weapon is back in front.
    if (active.bank == kRe6EvadeBank && active.index <= 3 && !g_active.cut && frame >= kRe6Layered[active.index].aimFrame && (HeldMaskOf(p) & 0xC00)) {
        g_active.cut = true;
        LOG("re6 evade: %s goes on under the aim at frame %.0f: %s", active.name, frame, StartRe6Layered(active.index, frame, true) ? "ok" : "refused");
        return;
    }
    // Every finisher cut by any action of player 1 once its victim is dead (user, 2026-11-19: "cut absolutely every finisher at the slightest
    // movement once he is done: he waits a lot and shields his head from the blood's spurt; if we move, all that must be cut", "any action
    // cuts the animation"): RE4 Remake's knife ones, RE9's axe ones (finishers, Grounds, Leg Back) and gun finishers - a direction held, the
    // aim held, or any game button newly pressed (not the prompt's own, held from the start), its victim dead, past its last blow.
    static uint32_t finisherHeldBefore = 0;
    if (!g_active.cut && g_active.only && (Re4rDecapMove(active.id) || GunFinisherShotFrame(active.id) >= 0.0f)) {
        int16_t victimHealth = 1;
        float wanted = 0.0f;
        const uint32_t held = HeldMaskOf(p), pressed = held & ~finisherHeldBefore;
        finisherHeldBefore = held;
        const float lastBlow = active.from2 <= active.to2 ? active.to2 : active.to;
        if (part > lastBlow && mem::Read(g_active.only + 0x1364, victimHealth) && victimHealth <= 0 &&
            (Player1InputYaw(wanted) || (held & 0xC00) || pressed)) {
            g_active.cut = true;
            LOG("wesker moves: %s cut by player 1's move at frame %.0f of %.0f (its victim dead), idle %s", active.name, frame, length,
                RequestPlayer(p, 0x00) ? "asked" : "failed");
            return;
        }
    }
    if (part >= active.end && !g_active.cut) {
        g_active.cut = true;
        if (Re6EvadeEnded(p, active)) return;
        LOG("wesker moves: %s cut at frame %.0f of %.0f, idle %s", active.name, frame, length,
            RequestPlayer(p, 0x00) ? "asked" : "failed");
    }
    // A blow heard without its damage (user, 2026-11-11: the first armed-zombie counter, "a blow's sound at the elbow"; its damage would kill
    // before he takes the weapon): its native impact on the pair's victim, once.
    if (!g_active.cue && g_active.only && frame >= SoundOnlyBlowFrame(active.id)) {
        g_active.cue = true;
        if (Re9WallMiddleBlow(active.id) >= 0) PlayMoveGrunt(p);  // RE9's stamps: a blow as the two others (THE TRAINER BLOW METHOD)
        PlayMoveImpact(active, g_active.only);
    }
    // RE9's gun finishers (user, 2026-11-17: "make the game really shoot: the native sound and a round taken off"): at Leon's shot, the gun's
    // own shot (gun_finisher.cpp) and the victim killed, its head blown.
    if (!g_active.shot && g_active.only) {
        const float shotAt = GunFinisherShotFrame(active.id);
        if (shotAt >= 0.0f && frame >= shotAt) {
            g_active.shot = true;
            GunFinisherShot(p);
            Strike(p, g_active.only, active);
        }
    }
    // The knife repair's sharpening (user, 2026-11-17: "no cry of Chris on the sharpening: RE9's sharpening sound instead"): RE9's own
    // cues at its frames (PlaySharpenCue).
    if (&active == &kCombat[kKnifeRepairMove]) {
        static constexpr struct { float frame; bool stroke; } kCues[] = { { 23.0f, false }, { 58.0f, true }, { 84.0f, true },
                                                                          { 143.0f, true }, { 169.0f, true }, { 255.0f, false } };
        for (int c = 0; c < static_cast<int>(std::size(kCues)); ++c)
            if (!(g_active.sharpen & (1u << c)) && frame >= kCues[c].frame) {
                g_active.sharpen = static_cast<uint8_t>(g_active.sharpen | (1u << c));
                if (frame < kCues[c].frame + 6.0f) PlaySharpenCue(kCues[c].stroke);
            }
    }
    // A knife escape's blade going in: the game's knife hit of the grabber's own bank (request 251: se_em10 / se_em20 one take, the
    // licker's se_em32 three; extracted 2026-11-16) where his right hand is.
    if (!g_active.stab && frame >= KnifeStabFrame(active.id)) {
        g_active.stab = true;
        uintptr_t victim = g_active.only ? g_active.only
                           : std::strcmp(active.id, kPlagaParryMove) == 0 ? g_plagaHeldUnit.load()
                                                                          : g_knifeEscapeHolder.load();
        bool alive = false;
        for (uintptr_t u : actors::Enemies()) alive = alive || u == victim;
        float at[3]{};
        if (alive && JointWorldById(p, 9, at)) PlayUnitSound(victim, 251, at);
        else if (alive) PlayKnifeHit(victim, 100.0f);
        LOG("wesker moves: %s: the knife goes in at frame %.0f, its sound on %08X %s", active.name, frame, static_cast<unsigned>(victim),
            alive ? "played" : "(no grabber)");
    }
    const int window = part >= active.from && part <= active.to ? 1 : part >= active.from2 && part <= active.to2 ? 2 : 0;
    TickWeaponSwing(p, active, part);  // the others the stolen weapon touches
    if (!window) return;
    if (window != g_active.window) {  // a new impact: every enemy may be hit again
        if (const uintptr_t pressed = g_re9FinisherAsked.load()) SettlePinned(pressed, "the trainer's blow");
        g_active.window = window;
        g_active.hits = 0;
        // Jill's throws: silent at the ground's impact (user, 2026-10-31: "no sound needed at the impact on the ground"). Chris's RE6 Leg
        // Back: no grunt at its kick, only at its elbow (user, 2026-11-10).
        const bool silent = window == 1 && std::strcmp(active.id, "melee.free_re6_chris_leg_back") == 0;
        if (active.damage > 0 && active.reaction != Reaction::Thrown && !silent) PlayMoveGrunt(p);
        // RE6's knife quick shot: the blade's swing at each slash (its motion has no sound event): the knife's own bank, request 1 (se_wp01
        // 1, the knife aim's swing).
        if (std::strncmp(active.id, "melee.free_re6_chris_knife_quick_shot", 37) == 0) {
            uintptr_t knife = 0;
            float at[3]{};
            if (mem::Read(p + 0x2634, knife) && knife && JointWorldById(p, 9, at)) PlayUnitSound(knife, 1, at);
        }
        // A pair's blows sound at their window even when the first one killed its victim (the elbow after a lethal kick). Not the RE6
        // throws (user, 2026-11-10: "remove the blow's sound on Leon's, Ada's, Helena's Head Flash, all those that are throws"): the
        // Head Flashes and Jake's Ground.
        // Leon's RE4 Remake back escape A too (user, 2026-11-13: "it is a throw: no blow's sound on the enemy at the contact; only on the B
        // variant, where Leon frees himself with an elbow").
        const bool throwing = (std::strstr(active.id, "free_re6_") != nullptr &&
                               (std::strstr(active.id, "head_flash") != nullptr || std::strstr(active.id, "jake_ground") != nullptr)) ||
                              std::strcmp(active.id, "melee.free_leon_r_escape_back") == 0;
        // The knife pairs: the knife's own hit on the victim (PlayKnifeHit) instead of a blow's (user, 2026-11-10: "it played a blow's
        // sound instead of a knife slash").
        // The machete disarm too, its Majini's own knife or sickle through it (user, 2026-11-11: "a knife's sound when I run the Majini
        // through with its knife in the counters against the knives, not the axe's: the one we validated").
        if ((std::strncmp(active.id, "melee.free_re9_axe_parry", 24) == 0 || std::strncmp(active.id, "melee.free_re9_axe_escape", 25) == 0) &&
            std::strcmp(active.id, "melee.free_re9_axe_parry_long") != 0 &&
            g_active.only) {  // RE9's axe in its body (the long weapon's ends with a kick: a blow's impact below)
            PlayKnifeHit(g_active.only, 120.0f);
        } else if (Re4rDecapMove(active.id) && g_active.only) {  // the blade in its neck: low on a lying one
            const bool lying = std::strncmp(active.id, "melee.free_leon_r_decap_down", 28) == 0 ||
                               std::strncmp(active.id, "melee.free_leon_r_decap_up", 26) == 0 || AxeGroundId(active.id);
            PlayKnifeHit(g_active.only, lying ? 25.0f : std::strstr(active.id, "_kneel") ? 80.0f : 140.0f);
        } else if ((Re6KnifePair(active.id) || std::strcmp(active.id, "melee.free_re6_common_machete_counter") == 0) && g_active.only) {
            PlayKnifeHit(g_active.only, 120.0f);
        } else if (active.victim >= 0 && active.damage > 0 && active.reaction != Reaction::Thrown && g_active.only && !throwing) {
            PlayMoveImpact(active, g_active.only);
        }
    }
    float pos[3]{};
    if (!mem::SafeRead(reinterpret_cast<void*>(p + 0x30), pos, sizeof(pos))) return;
    const float facing = g_active.yaw + (g_active.move->behind ? 3.14159265f : 0.0f);
    const LimbPoints limbs = ReadLimbs(p);
    for (uintptr_t e : actors::Enemies()) {
        bool done = false;
        for (int k = 0; k < g_active.hits; ++k) done = done || g_active.hit[k] == e;
        float ep[3]{};
        int16_t health = 0;
        if (done || g_active.hits >= 16 || (g_active.only && e != g_active.only) || !mem::Read(e + 0x1364, health) ||
            health <= 0 ||
            !mem::SafeRead(reinterpret_cast<void*>(e + 0x30), ep, sizeof(ep)))
            continue;
        const float dx = ep[0] - pos[0], dz = ep[2] - pos[2];
        if (!g_active.only) {
            if (dx * dx + dz * dz > 600.0f * 600.0f) continue;  // far: none of its boxes looked at
            bool zone = false;
            const char* limb = LimbContact(limbs, e, zone);
            if (zone) {
                if (dx * dx + dz * dz > kReach * kReach || std::fabs(ep[1] - pos[1]) > kHeight) continue;
                if (std::fabs(Wrap(std::atan2(dx, dz) - facing)) > kArc) continue;
                LOG("wesker moves: %s on %08X (no hurt shape: the zone)", g_active.move->name, static_cast<unsigned>(e));
            } else if (!limb) {
                continue;
            } else {
                LOG("wesker moves: %s, %s on %08X at %.0f%%", g_active.move->name, limb, static_cast<unsigned>(e), part * 100.0f);
            }
        }
        g_active.hit[g_active.hits++] = e;
        // RE6's knife moves wear the knife in hand once, at their first blow that lands (user, 2026-11-10).
        if (!g_active.worn) {
            // RE4 Remake's knife finishers wear as the throat cut, its Grounds as the knife Ground.
            const bool decapGround = std::strncmp(active.id, "melee.free_leon_r_decap_down", 28) == 0 ||
                                     std::strncmp(active.id, "melee.free_leon_r_decap_up", 26) == 0;
            const int which = std::strcmp(active.id, "melee.free_re6_common_knife_counter") == 0   ? 0
                              : std::strncmp(active.id, "melee.free_re9_axe_parry", 24) == 0       ? 0
                              : std::strcmp(active.id, "melee.free_re6_common_throat_cut") == 0  ? 1
                              : std::strcmp(active.id, "melee.free_re6_ground_attack_knife") == 0 ? 2
                              : decapGround                                                       ? 2
                              : Re4rDecapMove(active.id)                                          ? 1
                                                                                                   : -1;
            if (which < 0 && std::strncmp(active.id, "melee.free_re6_chris_knife_quick_shot", 37) == 0 && IsKnifeItem(PlayerHeldItem(p))) {
                g_active.worn = true;
                const float own = MoveCostOf(active.id);  // the table's wear, else a knife hit's
                if (own >= 0.0f) KnifeWearUnits(p == actors::Player(1) ? 1 : 0, own, active.name);
                else KnifeWearHit(p == actors::Player(1) ? 1 : 0);
            }
            if (which >= 0 && IsKnifeItem(PlayerHeldItem(p))) {
                g_active.worn = true;
                const float own = MoveCostOf(active.id);  // the table's wear, else the option's
                if (own >= 0.0f) KnifeWearUnits(p == actors::Player(1) ? 1 : 0, own, active.name);
                else KnifeWearRe6Move(p == actors::Player(1) ? 1 : 0, which);
            }
        }
        if (g_active.hits == 1 && g_active.move->reaction != Reaction::Thrown && !(g_active.move->victim >= 0 && g_active.only)) {
            // once a blow (a pair's at its window); the knife Ground: the knife's hit (user, 2026-11-10: "the blow's sound you play
            // instead of a knife's")
            if (std::strcmp(active.id, "melee.free_re6_ground_attack_knife") == 0) PlayKnifeHit(e, 40.0f);
            else if (std::strncmp(active.id, "melee.free_re6_chris_knife_quick_shot", 37) == 0) PlayKnifeHit(e, 110.0f);
            else PlayMoveImpact(*g_active.move, e);
        }
        Strike(p, e, *g_active.move);
    }
    // The RE6 melee's crate blows break the crates any limb touches (or the weapon in the hands: the fists); the knife's dash too (user,
    // 2026-11-23: "the crates do not break with a knife quick shot").
    if (&active == &kCombat[kRe6CrateHigh] || &active == &kCombat[kRe6CrateLow] ||
        std::strncmp(active.id, "melee.free_re6_chris_knife_quick_shot", 37) == 0)
        SlideBreakCrates(p, limbs, pos, 0xFF);
}

// Free player 1 (not dying, held or hurt: actions under 0x80).
// The free melee table's reactions (melee_tuning.cpp): blown off as by Chris's punch, the recoil of an Arm Front (its
// head flash prompt), a flinch without prompt; the other enemies their own hit reactions, as Strike gives them.
// `killHere`: a Majini the trainer's own strike left at 0 health dies at once (the game's hit has its own death).
bool ReactInPlace(uintptr_t p, uintptr_t enemy, int reaction, bool killHere) {
    int16_t health = 0;
    if (!p || !enemy || !mem::Read(enemy + 0x1364, health)) return false;
    if (IsMajiniEnemy(enemy)) {
        if (reaction == kReactionBlowOff) {  // at 0 health it dies when it lands; the big Majini too (the table's choice)
            AllowBigBlowOff(enemy);
            return MajiniBlowOff(enemy, p);
        }
        if (health <= 0) return killHere && MajiniDieNow(enemy);
        return reaction == kReactionRecoil ? ForceMajiniState(enemy, 1) : MajiniFlinch(enemy);
    }
    if (health <= 0) return false;
    bool reacted = false;
    if (IsClass(enemy, kJillVtable)) {
        reacted = RequestEnemy(enemy, 0x19);
    } else if (IsJillUnit(enemy)) {
        const int dmg = JillAction(enemy, "DmgBlowL");
        reacted = dmg >= 0 && RequestEnemy(enemy, static_cast<uint32_t>(dmg));
    } else if (IsClass(enemy, kWeskerVtable) || IsClass(enemy, kFinalWeskerVtable) || IsClass(enemy, kLinWeskerVtable)) {
        reacted = RequestEnemy(enemy, 0x58);
    } else if (IsClass(enemy, kReaperVtable)) {
        reacted = RequestEnemy(enemy, reaction == kReactionBlowOff ? 0x21 : 0x18);
    } else if (IsClass(enemy, kExecutionerClass) || IsClass(enemy, kNightmareExecutionerClass)) {
        reacted = RequestEnemy(enemy, 0x1D);
    } else if (IsClass(enemy, kChainsawClass)) {
        reacted = RequestEnemy(enemy, 0x17);
    }
    if (reacted && IsJillUnit(enemy)) {  // her getup after it (JillGetupRequest)
        const DWORD tick = GetTickCount();
        g_jillKnockedTick = tick ? tick : 1;
        g_jillKnocked = enemy;
    }
    return reacted;
}

uintptr_t FreePlayer1(bool carrierOk = false) {  // carrierOk: a parry just cut his move (its carrier action still on)
    if (g_re6Ground) return 0;  // on the ground (RE6): none of the trainer's moves until he is up (user, 2026-11-08)
    const uintptr_t p = actors::InGame() ? actors::Player(0) : 0;
    int16_t health = 0;
    uint32_t action = 0;
    // On foot only (user, 2026-10-28: Jill's slide in the boat took Chris off it and locked him).
    if (!p || !actors::OnFoot(p) || !mem::Read(p + 0x1364, health) || health < 1 || (health == 1 && !DyingActionsAllowed()) ||
        !mem::Read(p + 0x10E0, action) ||
        (action >= 0x80 && !(carrierOk && action == kCarrier)))
        return 0;
    return p;
}
}  // namespace

void ForceNextEnemyMotion(uintptr_t enemy, uint32_t motion);  // below

// swaps.cpp's SetMotion hook: Jill in Chris's side of the throw: another layer 0 motion her action asks (her knock down's
// next ones: "nothing happens on Jill", user) becomes it again from where it is, until it ends.
// The actor SetMotion hook (swaps.cpp): the forward roll asked face down starts at its frame 20.
void GroundRollStart(uintptr_t unit, uint32_t layer, uint32_t motion, uint32_t& blend, uint32_t& start) {
    if (layer == 0 && unit && unit == g_forcedStartUnit.load(std::memory_order_relaxed)) {  // ForceNextEnemyMotionFrom's frame
        g_forcedStartUnit = 0;
        const float from = g_forcedMotionStart.exchange(0.0f), over = g_forcedMotionBlend.exchange(0.0f);
        std::memcpy(&start, &from, sizeof(start));
        if (over > 0.0f) std::memcpy(&blend, &over, sizeof(blend));
        LOG("wesker moves: enemy %08X motion %X from frame %.0f (blend %.0f)", static_cast<unsigned>(unit), motion, from, over);
        return;
    }
    if (layer != 0 || !unit || unit != actors::Player(0) || (motion & 0xFFFF) != kForwardRollMotion ||
        static_cast<int32_t>(GetTickCount() - g_bellyRollAsked.load()) > 500)
        return;
    g_bellyRollAsked = 0;
    const float from = kForwardRollStart, over = 6.0f;
    std::memcpy(&start, &from, sizeof(start));
    std::memcpy(&blend, &over, sizeof(blend));
    LOG("wesker moves: player 1's forward roll from frame %.0f (face down)", from);
}

// The actor SetMotion hook (swaps.cpp), after WeskerMoveMotion: the move's motion just put starts at its frame (the
// blend kept).
void MoveBeginStart(uintptr_t unit, uint32_t layer, uint32_t& start) {
    const float begin = g_beginNow;
    g_beginNow = -1.0f;
    if (layer != 0 || !unit || unit != actors::Player(0) || begin <= 0.0f) return;
    std::memcpy(&start, &begin, sizeof(start));
    LOG("wesker moves: player 1's move from frame %.0f", begin);
}

void JillVictimMotion(uintptr_t unit, uint32_t layer, uint32_t& motion, uint32_t& blend, uint32_t& start) {
    if (layer != 0 || !unit || unit != g_jillVictim.load(std::memory_order_relaxed) || (motion & 0xFFFF) == kJill2VictimMotion)
        return;
    uint32_t current = 0;
    float frame = 0.0f, length = 0.0f;
    if (!mem::Read(unit + 0x384, current) || (current & 0xFFFF) != kJill2VictimMotion || !mem::Read(unit + 0x398, frame) ||
        !mem::Read(unit + 0x39C, length) || frame >= length - 2.0f)
        return;
    LOG("wesker moves: Jill %08X motion %X kept on Chris's side %X (frame %.0f of %.0f)", static_cast<unsigned>(unit), motion,
        kJill2VictimMotion, frame, length);
    motion = kJill2VictimMotion;
    const float zero = 0.0f;
    std::memcpy(&blend, &zero, sizeof(blend));
    std::memcpy(&start, &frame, sizeof(start));
}

// swaps.cpp's SetMotion hook: the death of an RE4 pair's side killed at the pair's blow (KillPairVictim) plays the
// pair's side on from where it was, without a blend.
void PairCorpseMotion(uintptr_t unit, uint32_t layer, uint32_t& motion, uint32_t& blend, uint32_t& start) {
    if (layer == 0 && unit && unit == g_corpseNative.load(std::memory_order_relaxed)) {  // a native death from part-way (TickThrown)
        g_corpseNative = 0;
        if (const uint32_t native = g_corpseNativeMotion.exchange(0)) motion = native;
        const float from = g_corpseNativeStart.load(), frames = 8.0f;
        std::memcpy(&start, &from, sizeof(start));
        std::memcpy(&blend, &frames, sizeof(blend));
        LOG("wesker moves: %08X death motion %X from its frame %.0f", static_cast<unsigned>(unit), motion, from);
        return;
    }
    if (layer != 0 || !unit || unit != g_pairCorpse.load(std::memory_order_relaxed)) return;
    g_pairCorpse = 0;
    if (static_cast<int32_t>(GetTickCount() - g_pairCorpseTick.load()) > 500) return;
    const float zero = 0.0f, from = g_pairCorpseFrame.load();
    // Its side still playing: left as it plays (user, 2026-11-19: "the front finisher still shifts now and then" - logged, at the death the
    // victim's hips jumped 84 cm against player 1 in one frame though its unit moved 7: the side started again from the death's frame has
    // its root taken from that frame, the body drawn off by the travel made so far, and its synchronised speed lost). swaps.cpp's
    // SetMotion hook leaves the layer alone (0xFFFFFFFF).
    uint32_t playing = 0;
    if (mem::Read(unit + 0x384, playing) && (playing & 0xFFFF) == (g_pairMotion.load() & 0xFFFF)) {
        LOG("wesker moves: %08X death motion %X: the pair's side %X goes on as it plays (frame %.0f)", static_cast<unsigned>(unit), motion,
            playing & 0xFFFF, from);
        motion = 0xFFFFFFFFu;
        return;
    }
    LOG("wesker moves: %08X death motion %X -> %X from frame %.0f (the pair's fall)", static_cast<unsigned>(unit), motion,
        g_pairMotion.load(), from);
    motion = g_pairMotion.load();
    std::memcpy(&blend, &zero, sizeof(blend));
    std::memcpy(&start, &from, sizeof(start));
}

// swaps.cpp's SetMotion hook, after the others: an RE4 pair's side (alive) going from the pair to one of the game's
// lying motions (em10_g05 0x52-0x57, 0x3C / 0x3D: the Majini's bank 5, a puppet's bank D) is turned and moved first,
// so that motion starts where the body lies: its origin under the hips, its facing from the head (opposite on the
// back, 6 degrees off along it on the belly), without a blend (scratchpad lying_poses.py, 2026-10-31).
void PairLyingRealign(uintptr_t unit, uint32_t layer, uint32_t motion, uint32_t& blend) {
    if (layer != 0 || !unit) return;
    const bool corpse = unit == g_corpseRealign.load(std::memory_order_relaxed);  // its own death after the pair's fall (any motion)
    if (!corpse && unit != g_pairVictim.load(std::memory_order_relaxed)) return;
    if (!corpse && static_cast<int32_t>(GetTickCount() - g_pairVictimTick.load()) > 20000) {
        g_pairVictim = 0;
        return;
    }
    uint32_t current = 0;
    const uint32_t bank = (motion >> 8) & 0xFF, slot = motion & 0xFF;
    const bool lyingBank = bank == (IsMajiniEnemy(unit) ? 5u : static_cast<uint32_t>(kMajiniRiseBank));
    bool faceUp = slot == 0x52 || slot == 0x54 || slot == 0x56 || slot == 0x3C;
    bool faceDown = slot == 0x53 || slot == 0x55 || slot == 0x57 || slot == 0x3D;
    if (corpse) {
        g_corpseRealign = 0;
        faceDown = g_corpseFaceDown.load();
        faceUp = !faceDown;
    }
    if (!mem::Read(unit + 0x384, current) || (current & 0xFFFF) != (g_pairMotion.load() & 0xFFFF) ||
        (!corpse && (!lyingBank || (!faceUp && !faceDown))))
        return;
    if (!corpse) g_pairVictim = 0;
    uintptr_t joints = 0;
    uint32_t count = 0;
    float hips[3]{}, head[3]{}, pos[3]{};
    uint8_t second = 0xFF;  // the Executioner's root on the floor first, its hips next (LyingOnBack)
    if (!mem::Read(unit + 0x318, joints) || !joints || !mem::Read(unit + 0x314, count) ||
        !mem::SafeRead(reinterpret_cast<void*>(joints + (mem::Read(joints + 0x90 + 7, second) && second == 0 ? 0x90 : 0) + 0x80), hips,
                       sizeof(hips)) ||
        !mem::SafeRead(reinterpret_cast<void*>(unit + 0x30), pos, sizeof(pos)))
        return;
    bool found = false;
    for (uint32_t j = 0; j < std::min<uint32_t>(count, 0x100) && !found; ++j) {
        uint8_t id = 0;
        found = mem::Read(joints + j * 0x90 + 7, id) && id == 4 &&
                mem::SafeRead(reinterpret_cast<void*>(joints + j * 0x90 + 0x80), head, sizeof(head));
    }
    if (!found) return;
    const float headYaw = std::atan2(head[0] - hips[0], head[2] - hips[2]);
    const float yaw = headYaw - (faceUp ? 3.14159265f : -0.105f);
    const float place[3] = { hips[0], pos[1], hips[2] };
    const float quat[4] = { 0.0f, std::sin(yaw * 0.5f), 0.0f, std::cos(yaw * 0.5f) };
    mem::SafeWrite(reinterpret_cast<void*>(unit + 0x30), place, sizeof(place));
    mem::SafeWrite(reinterpret_cast<void*>(unit + 0x40), quat, sizeof(quat));
    const float zero = 0.0f;
    std::memcpy(&blend, &zero, sizeof(blend));
    LOG("wesker moves: %08X lies after the pair: motion %X on its %s, moved %.0f cm under its hips, facing %.2f",
        static_cast<unsigned>(unit), motion, faceUp ? "back" : "belly",
        std::hypot(place[0] - pos[0], place[2] - pos[2]), yaw);
}

// Jill as Chris's side of her second throw (g_jillVictim): at his origin turned to him, her knock down playing em84evt
// 0x00 from her bank C.
void StartJillVictim(uintptr_t jill, const float* pos, float yaw) {
    if (!g_jill2EventList) g_jill2EventList = LoadList("uEm84", "pawn\\em\\em84\\motion\\em84evt");
    const int knock = IsClass(jill, kJillVtable) ? 0x1B : JillAction(jill, "DmgKnockDown");
    if (!g_jill2EventList || knock < 0 || !SetBank(jill, g_jill2EventList, kJill2VictimBank)) {
        LOG("wesker moves: Jill %08X not put in Chris's side of the throw (list %p, knock down %X)", static_cast<unsigned>(jill),
            g_jill2EventList, knock);
        return;
    }
    const float back = yaw + 3.14159265f;
    const float quat[4] = { 0.0f, std::sin(back * 0.5f), 0.0f, std::cos(back * 0.5f) };
    std::memcpy(g_jillVictimAt, pos, sizeof(g_jillVictimAt));
    std::memcpy(g_jillVictimQuat, quat, sizeof(g_jillVictimQuat));
    CollisionOff(jill);
    EnsurePlayerContactHook();
    mem::SafeWrite(reinterpret_cast<void*>(jill + 0x30), g_jillVictimAt, sizeof(g_jillVictimAt));
    mem::SafeWrite(reinterpret_cast<void*>(jill + 0x40), g_jillVictimQuat, sizeof(g_jillVictimQuat));
    g_jillVictimSince = GetTickCount();
    g_jillVictimSeen = false;
    g_jillVictim = jill;
    ForceNextEnemyMotion(jill, kJill2VictimMotion);
    const bool asked = RequestEnemy(jill, static_cast<uint32_t>(knock));
    LOG("wesker moves: Jill %08X in Chris's side of her throw (knock down %X %s, motion %X)", static_cast<unsigned>(jill), knock,
        asked ? "asked" : "refused", kJill2VictimMotion);
}

// Every frame (TickCombat): held at the origin while Chris plays the throw, then her collision back.
// Jill at 0 health still fighting (left so by the moves before the rule above): 1 health back, once per unit, so that
// the game's damage takes her on.
void RepairJillHealth() {
    static uintptr_t repaired = 0;
    for (uintptr_t e : actors::Enemies()) {
        int16_t health = 1;
        uint32_t action = 0;
        if (e == repaired || !IsJillUnit(e) || !mem::Read(e + 0x1364, health) || health > 0 || !mem::Read(e + 0x10E0, action))
            continue;
        const char* tail = ActionTail(e, action);
        bool down = action == 0x80000000;
        for (const char* state : { "Die", "Sleep", "Strip", "Pinion", "Core", "Caught", "Down", "Getup", "Appear", "Dmg" })
            down = down || std::strstr(tail, state);
        if (down) continue;
        repaired = e;
        mem::Write<int16_t>(e + 0x1364, 1);
        LOG("wesker moves: Jill %08X at 0 health in %s: 1 health back", static_cast<unsigned>(e), tail);
    }
}

void TickJillVictim() {
    RepairJillHealth();
    const uintptr_t jill = g_jillVictim.load(std::memory_order_relaxed);
    if (!jill) return;
    // Hers until Chris's side ends (it is longer than his catch): collision off, its motion kept (JillVictimMotion).
    uint32_t motion = 0;
    float frame = 0.0f, length = 0.0f;
    const bool playing = mem::Read(jill + 0x384, motion) && (motion & 0xFFFF) == kJill2VictimMotion &&
                         mem::Read(jill + 0x398, frame) && mem::Read(jill + 0x39C, length) && frame < length - 1.0f;
    if (playing) g_jillVictimSeen = true;
    const int32_t since = static_cast<int32_t>(GetTickCount() - g_jillVictimSince);
    if ((!playing && (g_jillVictimSeen || since > 1000)) || since > 8000) {
        CollisionBack(jill);
        g_jillVictim = 0;
        const DWORD tick = GetTickCount();  // her getup or Sleep after it (JillGetupRequest)
        g_jillKnockedTick = tick ? tick : 1;
        g_jillKnocked = jill;
        LOG("wesker moves: Jill %08X out of Chris's side of her throw", static_cast<unsigned>(jill));
    }
}

// Jill's throw on an enemy it has no throw for (forced_death.cpp then neither holds nor kills it).
std::atomic<uintptr_t> g_throwOther{ 0 };
std::atomic<DWORD> g_throwOtherTick{ 0 };

// A dodge of the Dodge sub-tab (RegisterWeskerMoves: free while a move plays).
bool IsDodgeMove(int k) {
    const char* id = kCombat[k].id;
    return std::strncmp(id, "melee.free_leon_dodge", 21) == 0 ||
           (std::strncmp(id, "melee.free_leon", 15) != 0 && std::strncmp(id, "melee.free_hunk", 15) != 0 && kCombat[k].damage == 0 &&
            !ThrowMove(k) && k != kThrow2Move);
}

// The dodges' stamina (user, 2026-11-09: "the dodges, the slide and the ground moves in the stamina system: with Endurance the refill held
// during their animation, with strict stamina their cost; a slider on each dodge's option, at its lowest below 0 the refill held only"):
// the dodges with a cost slider of their own (not the getups, the duck's pieces nor the slide, whose slider is its option's).
bool CostedDodge(int k) {
    const char* id = kCombat[k].id;
    return IsDodgeMove(k) && !std::strstr(id, "getup") && !std::strstr(id, "_rise") && !std::strstr(id, "crouch") &&
           std::strcmp(id, "melee.free_re6_slide") != 0;
}

float DodgeCostOf(const char* id) {
    if (std::strcmp(id, "melee.free_re6_slide") == 0) id = "player.re6_slide";
    const Feature* f = Find(id);
    return f && f->valueMax > f->valueMin ? f->value : -1.0f;
}

// The move just started paid now (its stamina given back if it ends before it could strike: TickCombatMove).
void NotePaid() {
    const DWORD tick = StaminaLastSpendTick();
    if (tick && g_active.move && static_cast<int32_t>(tick - g_active.start) >= -50) g_active.paid = tick;
}

// The line the move being started is tuned by (StartCombatMove): a kick group's row for the animation it drew.
const char* g_startTuning = nullptr;
int g_startTuningMove = -1;
void SpendForMove(int k) {
    if (IsDodgeMove(k)) {
        StaminaSpendDodge(DodgeCostOf(kCombat[k].id));
        return;
    }
    if (KnifeDurabilityMove(kCombat[k].id)) return;  // the knife's wear instead (at its blow)
    const float cost = MoveCostOf(g_startTuningMove == k && g_startTuning ? g_startTuning : kCombat[k].id);  // the table's (user, 2026-11-12)
    if (cost >= 0.0f) StaminaSpendCost(cost);
    else StaminaSpend();
}

// Starts an attack: facing the nearest enemy within 3 m, its motion, its hits and player 1's invulnerability.
// A joint's world place by its id (joints [unit +0x318], 0x90 each: +7 its id, +0x80 its world position).
bool JointWorldById(uintptr_t unit, uint8_t id, float (&out)[3]) {
    uintptr_t joints = 0;
    uint32_t count = 0;
    if (!mem::Read(unit + 0x318, joints) || !joints || !mem::Read(unit + 0x314, count) || count > 255) return false;
    for (uint32_t i = 0; i < count; ++i) {
        uint8_t jid = 0xFF;
        if (mem::Read(joints + i * 0x90 + 7, jid) && jid == id)
            return mem::SafeRead(reinterpret_cast<void*>(joints + i * 0x90 + 0x80), out, sizeof(out));
    }
    return false;
}

// Leon's front escape (re4_pairs_shared_origin.lmt 6; user, 2026-11-12: "both still pivot 10 degrees to the right: the Majini should stay in
// its first place and Chris place himself well against it"): the Majini left where it stands (placed by the pair, its body went round him), player
// 1 put at the pair's origin and yaw worked back from it. Its side's hips at frame 0 are 18 cm to the right of the pair's origin and 47 cm ahead
// (bone 0, scratchpad pair6_hips.py), its body facing the pair's way back (its pelvis about 177 degrees from a standing one's): the pair's yaw is
// the Majini's turned half round, its origin its hips less that offset. His own correction (15 cm left, 10 degrees) is made after it.
// Leon's RE4 Remake knife escape too (14: the Ganado's hips 9 cm to the left, 58 cm ahead, facing him; tools/re4r_pair_victim.py).
// Leon's RE4 Remake back escapes (18 / 20: the Ganado's hips 28 / 30 cm behind him, 7 cm to his left, facing his way): the pair's yaw is the
// Majini's body's own (its pelvis's front: its unit's yaw in its back hold is not sure to be its body's).
// RE4 pairs whose side is played nearer player 1 than its pair puts it (cm along his facing): Leon's RE4 Remake knife escape on a Majini
// (user, 2026-11-17: "in RE4's knife escapes on Majini, the Majini is too far by at least ten centimetres"), 12 cm.
struct Re4PairNearer {
    int victim;
    float cm;
    float left = 0.0f;  // and moved this much to his left (cm; a left-handed player's pair mirrored: to his right)
};
constexpr Re4PairNearer kRe4PairNearer[] = { { 14, 20.0f },  // then "still not near enough: another 8 cm" (20)
                                              // RE4 Remake's knife finishers (user, 2026-11-19: "Chris must be 5 cm nearer", then "in the
                                              // middle of the attack the knife does not touch the enemy"): his right hand ~10 cm from its
                                              // neck over the blade's frames (research/re4r_anims/live/pair_shift.py: 30 / 14 / 29 / 9 cm
                                              // unmoved, the hips 50+ / 28 / 52 / 30 cm apart after)
                                              { 70, 30.0f, 5.0f }, { 72, 12.0f },  // the front one 10 cm more and 5 cm to his left (user: "the back one is perfect")
                                              // the kneeling front one 10 cm to his left (user: "the Majini is too far to Chris's right", "5
                                              // cm more"), the kneeling back one 5 cm to his right (user: "Chris is too far right")
                                              { 74, 19.0f, 10.0f }, { 76, 0.0f, -5.0f },
                                              // RE9's axe finishers (user, 2026-11-19: "nearly all of them about 30 cm too far from the
                                              // enemy, the directions are right; but the front one with a two-handed slice is at the right
                                              // distance, 15 cm too far left"): the kneeling and wall ones 30 cm nearer, the two-handed
                                              // one (the kneeling front L, 96: Leon's hands 3-8 cm apart on the handle) 15 cm to his left
                                              // the kneeling front R (98: "triggered from the front but it puts Chris on the left") 10 cm
                                              // more and 10 cm to his left
                                              // the kneeling back L / R (102 / 104, the horizontal slices: "too near with the approach, 15 cm
                                              // back"), the vertical one (100) perfect
                                              // the kneeling front F (94, the vertical chop: "another dozen cm") 42 cm nearer
                                              { 94, 42.0f }, { 96, 0.0f, 15.0f }, { 98, 40.0f, 10.0f }, { 100, 30.0f }, { 102, 15.0f },
                                              { 104, 15.0f }, { 166, 30.0f }, { 168, 30.0f }, { 170, 30.0f }, { 172, 30.0f },
                                              { 174, 30.0f }, { 176, 30.0f } };
float Re4PairNearerCm(int victim) {
    for (const Re4PairNearer& n : kRe4PairNearer)
        if (n.victim == victim) return n.cm;
    return 0.0f;
}
float Re4PairLeftCm(int victim) {
    for (const Re4PairNearer& n : kRe4PairNearer)
        if (n.victim == victim) return n.left;
    return 0.0f;
}
struct StandingPair {
    int victim;
    float hx, hz;   // its side's hips at frame 0 in the pair's frame (cm, +x its left)
    bool behind;    // the pair's yaw = the Majini's body facing (its back to him), else its unit's yaw turned half round
    bool keepWay = false;  // player 1 kept on his way to it (the gun finishers: only nearer or further, never round it)
    float way = 999.0f;    // set: the side's body facing in the pair (degrees, its pelvis's front): the pair's yaw = its body's less it
};
// 14: its side moved kRe4PairNearer cm nearer him (58.4 in the pair).
constexpr StandingPair kStandingPairs[] = { { 6, -18.0f, 47.0f, false }, { 14, 9.1f, 38.4f, false }, { 18, 7.6f, -28.2f, true },
                                            { 20, 6.6f, -30.2f, true }, { 22, 40.2f, 67.5f, false },  // 22: Mendez mirrored, on Chris's left
                                            { 51, -27.1f, 108.5f, false, true }, { 52, -43.4f, 184.6f, false, true },
                                            { 53, -36.3f, 142.3f, false, true },  // RE9's gun finishers
                                            // RE4 Remake's knife finishers (tools/re4r_knife_pairs.py): front, back, kneeling front / back
                                            { 70, -31.8f, 83.0f, false }, { 72, -6.5f, 114.6f, true },  // nearer by kRe4PairNearer
                                            { 74, -33.4f, 91.8f, false },  // 10 cm to his left (kRe4PairNearer)
                                            { 76, -6.5f, 116.1f, true },  // 76: 5 cm to his right (kRe4PairNearer)
                                            // RE9's axe finishers and Leg Back (tools/re9_axe_pairs.py; their pelvis's way at frame 0)
                                            { 166, -27.1f, 193.6f, false, false, -172.0f }, { 168, -19.5f, 184.8f, false, false, -127.0f },
                                            { 170, -64.3f, 158.6f, false, false, 143.0f }, { 172, -18.4f, 163.6f, false, false, -12.0f },
                                            { 174, 44.9f, 118.3f, false, false, 33.0f }, { 176, -21.9f, 200.6f, false, false, -57.0f },
                                            { 94, -17.7f, 231.0f, false, false, 169.0f }, { 96, 7.0f, 150.4f, false, false, -146.0f },
                                            { 98, -0.8f, 170.8f, false, false, 124.0f }, { 100, -0.8f, 152.8f, false, false, -11.0f },
                                            { 102, -35.9f, 150.1f, false, false, 34.0f }, { 104, 68.4f, 151.7f, false, false, -56.0f },
                                            { 160, 15.8f, 113.0f, false, false, -5.0f } };

// A unit's hips (joint id 0): the Executioner's skeleton starts with a root on the floor (index 0, id 0 too) before its hips (index 1).
bool HipsWorld(uintptr_t e, float (&out)[3]) {
    uintptr_t joints = 0;
    uint8_t first = 0xFF, second = 0xFF;
    if (!mem::Read(e + 0x318, joints) || !joints || !mem::Read(joints + 7, first) || first != 0) return JointWorldById(e, 0, out);
    const uintptr_t hips = joints + (mem::Read(joints + 0x90 + 7, second) && second == 0 ? 0x90 : 0);
    return mem::SafeRead(reinterpret_cast<void*>(hips + 0x80), out, sizeof(out));
}

// A unit's body facing (radians): its pelvis's front (the joint after the hips, its world z axis +0x70, flattened); false if unknown.
bool BodyYaw(uintptr_t e, float& yaw) {
    uintptr_t joints = 0;
    uint8_t second = 0xFF;
    float front[3]{};
    if (!mem::Read(e + 0x318, joints) || !joints) return false;
    const uintptr_t first = joints + (mem::Read(joints + 0x90 + 7, second) && second == 0 ? 0x90 : 0);
    if (!mem::SafeRead(reinterpret_cast<void*>(first + 0x90 + 0x70), front, sizeof(front)) || std::hypot(front[0], front[2]) < 0.1f) return false;
    yaw = std::atan2(front[0], front[2]);
    return true;
}

bool AlignPlayerToStanding(uintptr_t p, uintptr_t e, const CombatMove& move) {
    const StandingPair* pair = nullptr;
    for (const StandingPair& sp : kStandingPairs)
        if (sp.victim == move.victim) pair = &sp;
    if (!pair) return false;
    float hips[3]{}, me[3]{}, q[4]{};
    if (!HipsWorld(e, hips) || !mem::SafeRead(reinterpret_cast<void*>(p + 0x30), me, sizeof(me)) ||
        !mem::SafeRead(reinterpret_cast<void*>(e + 0x40), q, sizeof(q)))
        return false;
    constexpr float kPi = 3.14159265f;
    float yaw = 2.0f * std::atan2(q[1], q[3]) + kPi;
    if (pair->behind && !BodyYaw(e, yaw)) yaw = YawOf(p);  // its back to him: his own way if its body's is unknown
    // RE4 Remake's front knife finishers: facing its body too (user, 2026-11-19: "a wall too near, the Majini teleports aside, rather on the
    // front ones, kneeling or standing" - after a wall crush or RE9's wall kick its unit's yaw is not its body's way).
    if (!pair->behind && pair->victim >= 70 && pair->victim <= 76) {
        float body = 0.0f;
        if (BodyYaw(e, body)) {
            LOG("wesker moves: %s: the Majini's body faces %.0f deg, its unit %.0f deg", move.name, body * 180.0f / kPi,
                (yaw - kPi) * 180.0f / kPi);
            yaw = body + kPi;
        }
    }
    if (pair->way < 900.0f) {  // its body's way in the pair (RE9's axe moves: the side player 1 stands on is the variant's)
        float body = 0.0f;
        if (BodyYaw(e, body))
            yaw = body - (g_pairMirror.load(std::memory_order_relaxed) ? -pair->way : pair->way) * kPi / 180.0f;
    }
    const float hx = g_pairMirror.load(std::memory_order_relaxed) ? -pair->hx : pair->hx, hz = pair->hz;  // a root's +x is its left
    // Its hips straight ahead of where he stands on his way to them: the pair's yaw from that way less the hips' own angle in the pair.
    if (pair->keepWay) yaw = std::atan2(hips[0] - me[0], hips[2] - me[2]) - std::atan2(hx, hz);
    const float c = std::cos(yaw), sn = std::sin(yaw);
    const float place[3] = { hips[0] - (hx * c + hz * sn), me[1], hips[2] - (-hx * sn + hz * c) };
    const float quat[4] = { 0.0f, std::sin(yaw * 0.5f), 0.0f, std::cos(yaw * 0.5f) };
    PlaceAt(p, place, quat, true);
    LOG("wesker moves: %s: player 1 placed against the Majini where it stands (%.0f cm from where he was, yaw %.0f deg)", move.name,
        std::hypot(place[0] - me[0], place[2] - me[2]), yaw * 180.0f / kPi);
    return true;
}

// Jake's Grounds on a lying Majini (user, 2026-11-10: "the enemy moves into place instead of Chris: Chris must place himself facing its
// legs"): it stays where it lies and player 1 is placed and turned for the pair. Its body's way (hips to head, joints 0 / 4) gives the
// pair's yaw: at the victim side's frame 0 that way is -175 degrees in its root's frame face up (re6_melee 88), -11 face down (89) - its
// feet towards player 1 both times (the face-up victim faces him, the face-down one has its back to him). Then the pair's own placement
// (kRe6PairPlaces, its frame-0 root) run backwards from where it lies gives player 1's place.
bool AlignPlayerToLying(uintptr_t p, uintptr_t e, const CombatMove& move) {
    const bool belly = std::strcmp(move.id, "melee.free_re6_jake_ground_belly") == 0;
    if (!belly && std::strcmp(move.id, "melee.free_re6_jake_ground") != 0) return false;
    float hips[3]{}, head[3]{}, at[3]{}, me[3]{}, root0[3]{};
    if (!JointWorldById(e, 0, hips) || !JointWorldById(e, 4, head) || !mem::SafeRead(reinterpret_cast<void*>(e + 0x30), at, sizeof(at)) ||
        !mem::SafeRead(reinterpret_cast<void*>(p + 0x30), me, sizeof(me)) || std::hypot(head[0] - hips[0], head[2] - hips[2]) < 10.0f)
        return false;
    constexpr float kPi = 3.14159265f;
    const float body = std::atan2(head[0] - hips[0], head[2] - hips[2]);
    const float mirror = g_pairMirror.load(std::memory_order_relaxed) ? -1.0f : 1.0f;
    const float victimYaw = body - mirror * (belly ? -11.0f : -175.0f) * kPi / 180.0f;
    const float yaw = belly ? victimYaw : victimYaw - kPi;  // the face-up victim faces him, the face-down one turns its back to him
    float distance = kRe6PairDistance, left = 0.0f;
    for (const Re6PairPlace& place : kRe6PairPlaces)
        if (std::strcmp(move.id, place.id) == 0) distance = place.distance, left = place.left;
    left *= mirror;
    PairRootAt(move.victim, 0.0f, root0);
    const float vc = std::cos(victimYaw), vs = std::sin(victimYaw), c = std::cos(yaw), s = std::sin(yaw);
    const float origin[2] = { at[0] - (root0[0] * vc + root0[2] * vs), at[2] - (-root0[0] * vs + root0[2] * vc) };
    const float place[3] = { origin[0] - distance * s - left * c, me[1], origin[1] - distance * c + left * s };
    const float quat[4] = { 0.0f, std::sin(yaw * 0.5f), 0.0f, std::cos(yaw * 0.5f) };
    mem::SafeWrite(reinterpret_cast<void*>(p + 0x30), place, sizeof(place));
    mem::SafeWrite(reinterpret_cast<void*>(p + 0x40), quat, sizeof(quat));
    mem::Write(p + 0x2A10, yaw);
    mem::Write(p + 0x1024, yaw);
    LOG("wesker moves: %s: player 1 placed at its %s legs (%.0f cm away, yaw %.0f deg), the Majini left where it lies", move.name,
        belly ? "face-down" : "face-up", std::hypot(place[0] - me[0], place[2] - me[2]),
        yaw * 180.0f / kPi);
    return true;
}

// RE4 Remake's knife Ground on a lying Majini (user, 2026-11-19: "take the four of each, played by where Chris stands"): it stays where it
// lies and player 1 is placed and turned for the pair, as Jake's Grounds. Per variant (tools/re4r_knife_pairs.py): the Ganado's hips at
// frame 0 in Leon's root frame (cm, +x his left) and its body's way there (hips -> head, degrees in that frame: world = his yaw + it).
// Face down / face up, four each: Leon from its feet, over its hips, from beyond its head, near its head (research/re4r_anims/live
// ground_top.png). The one asking player 1 the shortest way from where he stands is played.
struct Re4rGroundPair {
    const char* id;
    bool belly;
    float hx, hz, way;
};
constexpr Re4rGroundPair kRe4rGroundPairs[] = {
    { "melee.free_leon_r_decap_down_feet", true, 3.6f, 138.3f, -1.6f },
    { "melee.free_leon_r_decap_down_hips", true, -0.9f, 16.2f, -1.6f },
    { "melee.free_leon_r_decap_down_head", true, -2.0f, 199.1f, 178.6f },
    { "melee.free_leon_r_decap_down_head_near", true, -13.4f, 112.2f, 178.6f },
    { "melee.free_leon_r_decap_up_feet", false, 6.6f, 140.5f, 1.3f },
    { "melee.free_leon_r_decap_up_hips", false, 2.4f, 18.4f, 1.3f },
    { "melee.free_leon_r_decap_up_head", false, -0.3f, 194.0f, 179.5f },
    { "melee.free_leon_r_decap_up_head_near", false, -11.8f, 107.1f, 179.5f },
    // RE9's axe Grounds (tools/re9_axe_pairs.py; with one of RE9's axes only, Re4rGroundFor)
    { "melee.free_re9_axe_ground_up_feet", false, -18.5f, 147.1f, -2.0f },
    { "melee.free_re9_axe_ground_up_head", false, 1.0f, 243.7f, -177.0f },
    { "melee.free_re9_axe_ground_up_left", false, 57.6f, 222.7f, -140.0f },
    { "melee.free_re9_axe_ground_up_right", false, -27.9f, 194.7f, 146.0f },
    { "melee.free_re9_axe_ground_down_feet", true, -29.2f, 117.0f, 4.0f },
    { "melee.free_re9_axe_ground_down_head", true, 2.2f, 243.8f, 168.0f },
    { "melee.free_re9_axe_ground_down_left", true, 117.8f, 102.1f, -95.0f },
    { "melee.free_re9_axe_ground_down_right", true, -98.2f, 120.9f, 83.0f },
};

// Player 1's place and yaw for that variant on the lying Majini `e` (false: its body unknown).
bool Re4rGroundPlace(uintptr_t e, const Re4rGroundPair& pair, float (&place)[3], float& yaw) {
    float hips[3]{}, head[3]{};
    if (!HipsWorld(e, hips) || !JointWorldById(e, 4, head) || std::hypot(head[0] - hips[0], head[2] - hips[2]) < 10.0f) return false;
    const bool mirror = g_pairMirror.load(std::memory_order_relaxed);
    const float hx = mirror ? -pair.hx : pair.hx, way = (mirror ? -pair.way : pair.way) * 3.14159265f / 180.0f;
    yaw = std::atan2(head[0] - hips[0], head[2] - hips[2]) - way;
    const float c = std::cos(yaw), s = std::sin(yaw);
    place[0] = hips[0] - (hx * c + pair.hz * s);
    place[2] = hips[2] - (-hx * s + pair.hz * c);
    return true;
}

// The variant of its side (face down / up) nearest player 1: its index in kCombat, -1 if none.
int Re4rGroundFor(uintptr_t p, uintptr_t e) {
    float me[3]{};
    if (!p || !e || !mem::SafeRead(reinterpret_cast<void*>(p + 0x30), me, sizeof(me))) return -1;
    const bool belly = DownFaceDown(e);
    const bool axe = DecapWithAxe(p, false) && PairSlotLoaded(177);  // RE9's axe's Grounds, else the knife's
    int best = -1;
    float bestDistance = 1e9f;
    for (const Re4rGroundPair& pair : kRe4rGroundPairs) {
        float place[3]{}, yaw = 0.0f;
        if (pair.belly != belly || AxeGroundId(pair.id) != axe || !Re4rGroundPlace(e, pair, place, yaw)) continue;
        const float d = std::hypot(place[0] - me[0], place[2] - me[2]);
        if (d < bestDistance) bestDistance = d, best = CombatIndex(pair.id);
    }
    return best;
}

bool AlignPlayerToRe4rGround(uintptr_t p, uintptr_t e, const CombatMove& move) {
    for (const Re4rGroundPair& pair : kRe4rGroundPairs) {
        if (std::strcmp(move.id, pair.id) != 0) continue;
        float place[3]{}, me[3]{}, yaw = 0.0f;
        if (!mem::SafeRead(reinterpret_cast<void*>(p + 0x30), me, sizeof(me)) || !Re4rGroundPlace(e, pair, place, yaw)) return false;
        place[1] = me[1];
        const float quat[4] = { 0.0f, std::sin(yaw * 0.5f), 0.0f, std::cos(yaw * 0.5f) };
        PlaceAt(p, place, quat, true);
        LOG("wesker moves: %s: player 1 placed on the Majini lying %s (%.0f cm from where he was, yaw %.0f deg), it left where it lies",
            move.name, pair.belly ? "face down" : "face up", std::hypot(place[0] - me[0], place[2] - me[2]), yaw * 180.0f / 3.14159265f);
        return true;
    }
    return false;
}

// RE6's environmental executions (user, 2026-11-11: "replace the attacks on a staggered enemy by the executions against a wall, a table or
// a barrier", "more generous than RE6, where you must be stuck to the wall", "a tolerance slider"). Each pair is made with its obstacle
// straight ahead of player 1's place (research/re6_live/env_wall.py, the J'avo's head in his frame): the wall 186 cm ahead (its head
// pushed 120 cm on to it), the barrier from the side 127 cm (its back over it), the table from the front 144 cm (face down on it).
// Round the enemy the game's ledge probe (env_exec.cpp) finds the obstacles (16 ways, low sweeps at 70 and 95 cm, a high one at 150 cm:
// a wall meets both, a table or a barrier the low ones only); for each one and each pair of its kind the pair's place is the one whose
// obstacle is that one, along it where both units move least; the pair is played if neither moves more than the tolerance.
// From a height (user, 2026-11-11: "from above and from below, no stagger: close enough to the edge, the enemy and the player"): the
// ledge's face ahead of player 1's place (research/re6_live/env_ledge.py): from below 88 cm (the J'avo facing him: his body under the
// top up to 82, its toes at ~90) or 84 (its back: its heels), from above 40 (his toes on the top at ~32, the J'avo below from 95).
enum EnvKind { kEnvWall, kEnvLow, kEnvBelow, kEnvAbove, kEnvLedge, kEnvBarrierDrop };  // below: player 1 below the J'avo (it is on the ledge); ledge: a drop
struct EnvPairGeometry {
    const char* id;
    float obstacle;  // its obstacle's distance ahead of player 1's place (cm): a face, or a ledge's edge
    EnvKind kind;
    bool behind;     // the J'avo's back to him
    float decayFrom = 0.0f, decayTo = 0.0f;  // from below: the J'avo's frames coming down from the top
};
constexpr float kLedgeMinDrop = 150.0f;  // a drop's edge kicked off from this drop (cm; lower: the executions from a height)
constexpr float kLedgeKickReach = 100.0f;  // the enemy at most this far from the edge (cm)
constexpr float kNoFloorBelow = 5000.0f;  // the game's probe found no floor beyond (its "nothing below" is -999.6 m)
constexpr EnvPairGeometry kEnvPairs[] = {
    { "melee.free_re6_common_env_wall", 186.0f, kEnvWall, false },
    { "melee.free_re6_common_env_table_side", 127.0f, kEnvLow, false },
    { "melee.free_re6_common_env_table_front", 144.0f, kEnvLow, true },
    { "melee.free_re6_common_env_below_facing", 88.0f, kEnvBelow, false, 60.0f, 100.0f },
    { "melee.free_re6_common_env_below_behind", 84.0f, kEnvBelow, true, 98.0f, 134.0f },
    { "melee.free_re6_common_env_above_facing", 40.0f, kEnvAbove, false },
    { "melee.free_re6_common_env_above_behind", 40.0f, kEnvAbove, true },
    // A drop's edge: the kick (no pair, its enemy never moved), the enemy within kLedgeKickReach of the edge, facing player 1 or not.
    { "melee.free_re6_common_ledge_kick", 80.0f + kLedgeKickReach, kEnvLedge, false },
    // A barrier over a drop (research/re6_live/env_push_edge.py): the J'avo's feet over its line at frame 96 / 86 of its side, 276.7 /
    // 223.5 cm ahead of player 1's place; a Majini nearer it than RE6's start is not moved back (pushed over sooner).
    { "melee.free_re6_common_env_barrier_behind", 272.0f, kEnvBarrierDrop, true },
    { "melee.free_re6_common_env_barrier_facing", 220.0f, kEnvBarrierDrop, false },
};
const EnvPairGeometry* EnvGeometryOf(int k) {
    for (const EnvPairGeometry& g : kEnvPairs)
        if (CombatIndex(g.id) == k) return &g;
    return nullptr;
}
bool EnvHeightTolerance(float& tolerance);  // swaps.cpp: "Exécutions d'une hauteur (RE6)" on, its tolerance (cm)
bool EnvFreeDrops();    // swaps.cpp: "Poussées dans le vide sans étourdir" (off by default: a staggered enemy)
bool EnvFreeHeights();  // swaps.cpp: "Exécutions d'une hauteur sans étourdir" (on by default)
bool EnvWallTolerance(float& tolerance);  // swaps.cpp: "Exécutions contre le décor (RE6)" on, its tolerance (cm)
int EnvWallStyle();  // swaps.cpp: "Exécutions contre un mur : RE6, RE9 ou les deux" (0 RE6, 1 RE9, 2 at random)
// RE9's wall executions (kRe9WallPairs) one by one (user, 2026-11-17: "for the test play them one by one"; then "the cycle does the job, no
// need of a random draw"): the next one, moved on when it is played (AlignPlayerToObstacle).
constexpr bool kRe9WallCycle = true;
std::atomic<int> g_re9StampNext{ 0 }, g_re9KickNext{ 0 };  // kRe9WallPairs 0-5 the stamps, 6-11 the kicks
// The Majini a kick pinned and left alive (g_re9Pinned, TickThrown): its next wall execution is a stamp (the finisher), whatever its health.
bool Re9PinnedNow(uintptr_t enemy) {  // held, or let go for its Finisher (8 s from the pin)
    return enemy && enemy == g_re9Pinned.load() && static_cast<int32_t>(GetTickCount() - g_re9PinnedTick.load()) < 8000;
}
// The cycle takes the next one, in its order, that fits within the option's tolerance (user, 2026-11-17: "the pair still slides with
// Chris's momentum: I did an execution on a wall and we ended up on another wall" - the cycled one had its own 220 cm tolerance: player 1
// slid up to 2 m to its place).
// "RE6 et RE9 au hasard": RE9's for the next execution, drawn again after each wall execution (the checks every 100 ms keep one choice).
std::atomic<bool> g_wallMixRe9{ true };

struct EnvObstacle {
    float n[2];   // its horizontal normal (towards the enemy)
    float dist;   // the enemy's distance to it
    float d;      // its plane: n . (x, z) + d = 0
    bool wall;
    float top;    // the top found just past its face, from the enemy's floor (-1: none)
    bool ledge = false;  // a drop's edge (the floor beyond far below, or the game's climb-down bit 0x400), no wall to strike against
    bool barrier = false;  // that edge a barrier or a wall's face (the game's plain wall bit 0x100): the push over it
    uint32_t bits = 0;   // the game's sweep's crossing bits (+0xA0)
    uint32_t lowBits = 0, highBits = 0;  // the low (70 / 95 cm) and high (150 cm) sweeps' (research: the drops' invisible walls)
    float below = 0.0f;  // its point 40 cm inside (+0x70) from the enemy's floor
};

// The obstacle's span in front of `from` (user, 2026-11-11: "the animation finds the wall but often misses it one way or the other, above
// all with thin walls like columns"): sweeps straight at it at `height` from points along it each side (every 10 cm up to 60), those that
// meet it at about its distance; false when the one straight ahead misses. `lo` / `hi`: the span along his left axis (cm from `from`).
// Then (user, 2026-11-11: "give the wall executions priority over the weapon steal: I place an enemy near a wall and get the steal" - the
// straight sweep at 130 cm missed a wall the low sweeps had met): the heights tried in turn, every 20 cm up to a metre each side, the run of
// sweeps meeting it nearest the enemy (the enemy slid along to it), 40 cm off its distance at most.
bool ObstacleSpan(const float* from, const float (&n)[2], float dist, const float* heights, int count, float& lo, float& hi) {
    const float yaw = std::atan2(-n[0], -n[1]);
    const float l[2] = { std::cos(yaw), -std::sin(yaw) };
    for (int h = 0; h < count; ++h) {
        auto meets = [&](float side) {
            const float at[3] = { from[0] + l[0] * side, from[1], from[2] + l[1] * side };
            EnvHit hit;
            if (!EnvProbe(at, yaw, heights[h], dist + 50.0f, 6.0f, hit)) return false;
            const float met = (at[0] - hit.point[0]) * n[0] + (at[2] - hit.point[2]) * n[1];  // how far along the normal
            return std::fabs(met - dist) < 40.0f;
        };
        bool met[11]{};
        bool any = false;
        for (int k = 0; k < 11; ++k) any = (met[k] = meets(-100.0f + 20.0f * static_cast<float>(k))) || any;
        if (!any) continue;
        int best = -1;
        for (int step = 0; step <= 5 && best < 0; ++step) {
            if (met[5 + step]) best = 5 + step;
            else if (met[5 - step]) best = 5 - step;
        }
        int a = best, b = best;
        while (a > 0 && met[a - 1]) --a;
        while (b < 10 && met[b + 1]) ++b;
        lo = -100.0f + 20.0f * static_cast<float>(a);
        hi = -100.0f + 20.0f * static_cast<float>(b);
        return true;
    }
    return false;
}

// `avoid`: player 1's feet (a sweep meeting him is no obstacle). A wall or a low obstacle: the game's own sweep (40 cm up, radius 35, as
// its crossings' probe; user, 2026-11-11: "the barrier where I am is taken for a wall: mind the windows, the barriers and other low things"
// - RE5's low barriers carry invisible walls up high, met by the 150 cm sweep; a sweep down finds nothing, the probe meets no floor) gives
// flags 0x18 and a top (+0x70) on a low obstacle, 4 on a wall (research logs 2026-11-11: a 66 cm top read so).
int FindEnvObstacles(const float* at, const float* avoid, float reach, EnvObstacle* out, int max) {
    constexpr float kPi = 3.14159265f;
    int count = 0;
    for (int i = 0; i < 16 && count < max; ++i) {
        const float yaw = static_cast<float>(i) * kPi / 8.0f;
        const float way[2] = { std::sin(yaw), std::cos(yaw) };
        // Its plane met by a sweep at `height`, facing the sweep: the enemy's horizontal distance to it.
        auto plane = [&](const EnvHit& hit, float& dist, float (&n)[2], float& d) {
            if (std::fabs(hit.normal[1]) > 0.35f || std::hypot(hit.point[0] - avoid[0], hit.point[2] - avoid[2]) < 45.0f) return false;
            const float len = std::hypot(hit.normal[0], hit.normal[2]);
            n[0] = hit.normal[0] / len;
            n[1] = hit.normal[2] / len;
            if (-(n[0] * way[0] + n[1] * way[1]) < 0.6f) return false;  // not across this way
            d = (hit.d + hit.normal[1] * hit.point[1]) / len;
            dist = n[0] * at[0] + n[1] * at[2] + d;
            return dist > -5.0f && dist < reach + 20.0f;
        };
        uint32_t lastBits = 0;
        auto sweep = [&](float height, float& dist, float (&n)[2], float& d) {
            EnvHit hit;
            const bool met = EnvProbe(at, yaw, height, reach, 10.0f, hit) && plane(hit, dist, n, d);
            lastBits = met ? hit.bits : 0u;
            return met;
        };
        float low = 0.0f, high = 0.0f, n[2]{}, nh[2]{}, d = 0.0f, dh = 0.0f;
        float low2 = 0.0f, n2[2]{}, d2 = 0.0f;
        bool hasLow = sweep(70.0f, low, n, d);
        uint32_t lowBits = lastBits;
        if (sweep(95.0f, low2, n2, d2) && (!hasLow || low2 < low)) {
            hasLow = true;
            low = low2, n[0] = n2[0], n[1] = n2[1], d = d2;
            lowBits = lastBits;
        }
        // The game's sweep, from 60 cm back (its sphere clear of the obstacle at the start).
        const float back[3] = { at[0] - way[0] * 60.0f, at[1], at[2] - way[1] * 60.0f };
        EnvHit game;
        float gameDist = 0.0f, gn[2]{}, gd = 0.0f;
        const bool gameHit = EnvProbe(back, yaw, 40.0f, reach + 60.0f, 35.0f, game) && plane(game, gameDist, gn, gd);
        if (!hasLow && gameHit) {
            hasLow = true;
            low = gameDist, n[0] = gn[0], n[1] = gn[1], d = gd;
        }
        if (!hasLow) continue;
        const float gameTop = gameHit && (game.flags & 0x18) && std::fabs(gameDist - low) < 30.0f ? game.top[1] - at[1] : -1.0f;
        const bool lowTop = gameTop >= 50.0f && gameTop <= 140.0f;
        const bool hasHigh = sweep(150.0f, high, nh, dh);
        const uint32_t highBits = lastBits;
        // The game's own sweep calling it a wall (flags 4, no top; user, 2026-12-01: "the wall in front of me was taken for a barrier over a
        // void, I pushed an enemy through it" - logged: "a low obstacle" with the game's flags 4, the 150 cm sweep missing it there): a wall.
        const bool gameWall = gameHit && !lowTop && (game.flags & 0x4) && !(game.flags & 0x18) && std::fabs(gameDist - low) < 30.0f;
        const bool wall = !lowTop && ((hasHigh && std::fabs(high - low) < 25.0f) || gameWall);
        if (!lowTop && hasHigh && !wall && high < low + 40.0f) continue;  // something else above it
        // A drop's invisible wall (user, 2026-11-16: "the invisible walls where I can go down are taken for walls: Chris smashed the enemy's
        // head in the void"): the game's own sweep gives its climb-down bit 0x400 there (as on the user's 100 cm ledge, 2026-11-11), its point
        // 40 cm inside (+0x70) on the floor below.
        // Then (user, 2026-11-16: "it is rather a barrier"; the scan there: bits 0x100 at every height, as a wall, but the game's point 40 cm
        // inside 250 cm under the enemy's floor): its point inside (+0x70) far below, checked to lie 20-80 cm past the face (not left unset).
        // Not where nothing collides beyond (user, 2026-11-18: "off the main path the edges have textures but no collision: the game thinks
        // there is a void and instead of the barrier's execution Chris pushes the enemy over it, through the wall"): the game's point inside
        // is then its "nothing below" (-999.6 m; the scan at the user's wall: a barrier over a drop, its inside point -99963 cm) - a real
        // drop has its floor a few metres down. That edge is no drop: a wall or a low barrier, as its sweeps find it.
        const bool noFloor = gameHit && game.top[1] - at[1] < -kNoFloorBelow;
        bool deep = false;
        if (gameHit && !noFloor && std::fabs(gameDist - low) < 30.0f) {
            const float inside = -(n[0] * game.top[0] + n[1] * game.top[2] + d);  // past the face
            deep = inside > 20.0f && inside < 80.0f && game.top[1] - at[1] < -kLedgeMinDrop;
        }
        const bool ledge = !noFloor && (deep || (gameHit && (game.bits & 0x400) && std::fabs(gameDist - low) < 30.0f));
        const bool barrier = ledge && (game.bits & 0x100) != 0;
        bool same = false;
        for (int j = 0; j < count && !same; ++j)
            same = out[j].n[0] * n[0] + out[j].n[1] * n[1] > 0.95f && std::fabs(out[j].dist - low) < 15.0f && out[j].wall == wall;
        if (same) continue;
        out[count++] = { { n[0], n[1] }, low, d, wall, lowTop ? gameTop : (gameHit ? -2.0f - static_cast<float>(game.flags) : -1.0f), ledge, barrier,
                         gameHit ? game.bits : 0u, lowBits, highBits, gameHit ? game.top[1] - at[1] : 0.0f };
    }
    return count;
}

int EnvExecutionFor(uintptr_t p, uintptr_t enemy, int only, float tolerance, bool quiet) {
    if (tolerance < 0.0f && !EnvWallTolerance(tolerance)) return -1;
    if (!p || !enemy || !IsMajiniEnemy(enemy)) return -1;
    // The walls, tables and barriers need a staggered enemy (user, 2026-11-11); the drops not (user, 2026-11-16: "as the executions from a
    // height: in RE6 a prompt as soon as one is ready, no stagger needed" - TickDropPrompt).
    // An enemy in finisher position (RE9's pinned one): no execution against the scenery at all, RE6's included (user, 2026-11-17).
    if (Re9PinnedNow(enemy)) return -1;
    const bool dropsOnly = !Re6Staggered(enemy);
    // Then (user, 2026-11-17): "the pushes need a stagger again, an option unticked by default for the current behaviour".
    if (dropsOnly && !EnvFreeDrops()) return -1;
    float at[3]{}, me[3]{}, quat[4]{};
    if (!mem::SafeRead(reinterpret_cast<void*>(enemy + 0x30), at, sizeof(at)) || !mem::SafeRead(reinterpret_cast<void*>(p + 0x30), me, sizeof(me)) ||
        !mem::SafeRead(reinterpret_cast<void*>(enemy + 0x40), quat, sizeof(quat)) || std::fabs(at[1] - me[1]) > 40.0f)
        return -1;
    constexpr float kPi = 3.14159265f;
    const float enemyYaw = 2.0f * std::atan2(quat[1], quat[3]);
    EnvObstacle found[16];
    const int count = FindEnvObstacles(at, me, 150.0f + tolerance, found, 16);
    int best = -1;
    float bestCost = 1e9f;
    EnvPlan plan;
    // The walls: RE6's pair or RE9's (EnvWallStyle); RE9's best as the cycle wants it (forced) or any (fallback).
    const int style = EnvWallStyle();
    const bool re9Turn = style == 1 || (style == 2 && g_wallMixRe9.load());
    // A lethal blow: a stamp (its head blown); one it survives: a kick pinning it, open to the game's Finisher (Re9PinnedNow).
    int16_t enemyHealth = 0;
    mem::Read(enemy + 0x1364, enemyHealth);
    bool re9Kill = false;
    const int re9Damage = Re9WallDamage(re9Kill);
    const bool re9Lethal = re9Kill || enemyHealth <= re9Damage;
    const int kickCycled = 6 + g_re9KickNext.load() % 6;
    const int cycled = !kRe9WallCycle ? -1 : re9Lethal ? g_re9StampNext.load() % 6 : kickCycled;
    bool bestIsWall = false;
    struct Re9Pick {
        int move = -1;
        float cost = 1e9f;
        EnvPlan plan;
    } picks[std::size(kRe9WallPairs)];  // each one's cheapest place within the tolerance
    for (int i = 0; i < count; ++i) {
        const EnvObstacle& o = found[i];
        const float yaw = std::atan2(-o.n[0], -o.n[1]);  // towards it
        const float l[2] = { std::cos(yaw), -std::sin(yaw) };  // his left
        const float distP = o.n[0] * me[0] + o.n[1] * me[2] + o.d;
        const float el = (at[0] - me[0]) * l[0] + (at[2] - me[2]) * l[1];
        // An obstacle beyond the enemy as seen from player 1 first (user, 2026-11-11: "with the wall at the side Chris strikes sideways, across
        // the wall": a side wall chosen turned him to it): its way off the way from him to the enemy costs (80 cm for a half turn), more than
        // 110 degrees off (behind him) refused; then 70 refused the walls the user meant ("I place an enemy near a wall and get the steal").
        // A drop's edge: the push off it (n° 25 / 26), from 1.5 m of drop (lower ledges: the executions from a height).
        if (o.ledge && o.below > -kLedgeMinDrop) {
            if (!quiet) LOG("env executions: a drop's invisible wall %.0f cm away (way %.0f deg, bits %X, the floor beyond %.0f cm): too low a drop",
                            o.dist, yaw * 180.0f / kPi, o.bits, o.below);
            continue;
        }
        const float off = std::hypot(at[0] - me[0], at[2] - me[2]) > 40.0f
                              ? std::fabs(std::remainder(yaw - std::atan2(at[0] - me[0], at[2] - me[2]), 2.0f * kPi))
                              : 0.0f;
        if (off > 110.0f * kPi / 180.0f) {
            if (!quiet) LOG("env executions: %s %.0f cm away (way %.0f deg) behind player 1", o.wall ? "a wall" : "a low obstacle", o.dist,
                            yaw * 180.0f / kPi);
            continue;
        }
        // The enemy at the obstacle (user, 2026-11-11: "the enemy must always be at the wall"): its span in front of the enemy where its head
        // meets it (a wall at 130 cm, a low obstacle under its top); the enemy kept where it is along it, inside the span by 15 cm, its middle
        // when narrower than 30.
        const float wallHeights[] = { 130.0f, 110.0f, 150.0f, 90.0f };
        const float lowHeights[] = { o.top > 0.0f ? std::max(45.0f, o.top - 12.0f) : 80.0f, 70.0f, 95.0f, 55.0f };
        float lo = 0.0f, hi = 0.0f;
        if (!ObstacleSpan(at, o.n, o.dist, o.wall ? wallHeights : lowHeights, 4, lo, hi)) {
            if (!quiet) LOG("env executions: %s %.0f cm away (way %.0f deg) not straight in front of the enemy", o.wall ? "a wall" : "a low obstacle",
                            o.dist, yaw * 180.0f / kPi);
            continue;
        }
        const float target = hi - lo < 40.0f ? (lo + hi) * 0.5f : std::clamp(0.0f, lo + 20.0f, hi - 20.0f);
        for (const EnvPairGeometry& g : kEnvPairs) {
            const int k = CombatIndex(g.id);
            if (g.kind != (o.barrier ? kEnvBarrierDrop : o.ledge ? kEnvLedge : o.wall ? kEnvWall : kEnvLow) || k < 0 || (only >= 0 && k != only))
                continue;
            if (dropsOnly && g.kind != kEnvLedge && g.kind != kEnvBarrierDrop) continue;
            if (g.kind == kEnvWall && style == 1) continue;  // "RE9 seul"
            float ahead = kRe6PairDistance, left = 0.0f;
            for (const Re6PairPlace& place : kRe6PairPlaces)
                if (std::strcmp(g.id, place.id) == 0) ahead = place.distance, left = place.left;
            // A drop: the Majini nearer its edge than RE6's start stays at its distance (pushed over sooner), never past it.
            float obstacle = g.obstacle, along = target;
            if (g.kind == kEnvBarrierDrop) {  // a Majini nearer the barrier than RE6's start stays there (pushed over sooner)
                if (o.dist < 15.0f) continue;
                obstacle = std::min(g.obstacle, o.dist + ahead);
            } else if (g.kind == kEnvLedge) {  // the kick: its enemy where it stands, player 1 behind it on the edge's normal
                if (o.dist < 15.0f || o.dist > g.obstacle - ahead) continue;
                obstacle = o.dist + ahead;
                along = 0.0f;
            }
            // Along the obstacle's normal both places are fixed; along it the J'avo at `target`, player 1 wherever that puts him.
            const float vn = obstacle - ahead - o.dist, pn = obstacle - distP;
            const float s = along - left;
            const float moveV = std::hypot(vn, along), moveP = std::hypot(pn, el + s);
            // The J'avo's turn: its side faces him (its back to the obstacle) or turns its back to him (facing the obstacle).
            float turn = std::fabs(std::remainder(enemyYaw - (g.behind ? yaw : yaw + kPi), 2.0f * kPi));
            const float cost = std::max(moveV, moveP) + turn / kPi * 40.0f + off / kPi * 80.0f;
            if (!quiet)
            LOG("env executions: %s: %s %.0f cm away (way %.0f deg, its top %.0f cm, %.0f cm wide there; bits game %X low %X high %X, inside "
                "%.0f cm): the Majini moved %.0f cm, player 1 %.0f cm, turned %.0f deg", g.id + 22,
                o.barrier ? "a barrier over a drop" : o.ledge ? "a drop's edge" : o.wall ? "a wall" : "a low obstacle", o.dist,
                yaw * 180.0f / kPi, o.ledge ? o.below : o.top,
                hi - lo + 10.0f, o.bits, o.lowBits, o.highBits, o.below, moveV,
                moveP, turn * 180.0f / kPi);
            if (std::max(moveV, moveP) > tolerance || cost >= bestCost) continue;
            // His place: the enemy moved on to the obstacle's distance, then along it.
            const float q[2] = { at[0] + (obstacle - o.dist) * o.n[0], at[2] + (obstacle - o.dist) * o.n[1] };
            const float origin[3] = { q[0] + s * l[0], me[1], q[1] + s * l[1] };
            // Nothing between him and that place.
            const float way = std::hypot(origin[0] - me[0], origin[2] - me[2]);
            EnvHit hit;
            if (way > 15.0f && EnvProbe(me, std::atan2(origin[0] - me[0], origin[2] - me[2]), 60.0f, way, 20.0f, hit) &&
                std::hypot(hit.point[0] - me[0], hit.point[2] - me[2]) < way - 10.0f) {
                if (!quiet) LOG("env executions: %s: something in his way to its place", g.id + 22);
                continue;
            }
            best = k;
            bestCost = cost;
            bestIsWall = g.kind == kEnvWall;
            plan.yaw = yaw;
            std::memcpy(plan.origin, origin, sizeof(origin));
            plan.ledge = g.kind == kEnvLedge || g.kind == kEnvBarrierDrop;
            plan.edgeN[0] = o.n[0];
            plan.edgeN[1] = o.n[1];
            plan.edgeD = o.d;
        }
        // RE9's (kRe9WallPairs): player 1 turned so that the wall is at the pair's way from his facing (yaw - its angle), the Majini moved
        // along the wall's normal to the pair's distance from it (kept where it is along the wall, as RE6's), player 1 behind it by the pair's
        // offset; its cost as RE6's, his turn from his way to the enemy counted (80 cm a half turn).
        if (!re9Turn || dropsOnly || !o.wall || o.ledge || o.barrier) continue;
        const float toEnemy = std::atan2(at[0] - me[0], at[2] - me[2]);
        const bool distant = std::hypot(at[0] - me[0], at[2] - me[2]) > 40.0f;
        for (int v = 0; v < static_cast<int>(std::size(kRe9WallPairs)); ++v) {
            const Re9WallPair& r = kRe9WallPairs[v];
            const int k = CombatIndex(r.id);
            if (k < 0 || (only >= 0 && k != only) || (v < 6) != re9Lethal) continue;  // the stamps lethal, the kicks not
            const float th = r.wallDeg * kPi / 180.0f;
            const float pyaw = yaw - th;
            const float F[2] = { std::sin(pyaw), std::cos(pyaw) }, L[2] = { std::cos(pyaw), -std::sin(pyaw) };
            const float wallGap = r.wallCm - (r.ahead * std::cos(th) + r.left * std::sin(th));  // the Majini's distance to the wall
            const float vn = wallGap - o.dist;
            const float along = target;
            const float a2[2] = { at[0] + vn * o.n[0] + along * l[0], at[2] + vn * o.n[1] + along * l[1] };
            const float origin[3] = { a2[0] - r.ahead * F[0] - r.left * L[0], me[1], a2[1] - r.ahead * F[1] - r.left * L[1] };
            const float moveV = std::hypot(vn, along), moveP = std::hypot(origin[0] - me[0], origin[2] - me[2]);
            const float turn = std::fabs(std::remainder(enemyYaw - (pyaw + r.yawDeg * kPi / 180.0f), 2.0f * kPi));
            const float face = distant ? std::fabs(std::remainder(pyaw - toEnemy, 2.0f * kPi)) : 0.0f;
            const float cost = std::max(moveV, moveP) + turn / kPi * 40.0f + face / kPi * 80.0f;
            if (!quiet)
                LOG("env executions: %s%s: a wall %.0f cm away (way %.0f deg): the Majini moved %.0f cm, player 1 %.0f cm, turned %.0f deg, "
                    "he turns %.0f deg", r.id + 15, v == cycled ? " (its turn)" : "", o.dist, yaw * 180.0f / kPi, moveV, moveP,
                    turn * 180.0f / kPi, face * 180.0f / kPi);
            Re9Pick& pick = picks[v];
            if (std::max(moveV, moveP) > tolerance || cost >= pick.cost) continue;
            const float way = std::hypot(origin[0] - me[0], origin[2] - me[2]);
            EnvHit hit;
            if (way > 15.0f && EnvProbe(me, std::atan2(origin[0] - me[0], origin[2] - me[2]), 60.0f, way, 20.0f, hit) &&
                std::hypot(hit.point[0] - me[0], hit.point[2] - me[2]) < way - 10.0f) {
                if (!quiet) LOG("env executions: %s: something in his way to its place", r.id + 15);
                continue;
            }
            pick.move = k;
            pick.cost = cost;
            pick.plan = {};
            pick.plan.yaw = pyaw;
            std::memcpy(pick.plan.origin, origin, sizeof(origin));
            pick.plan.edgeN[0] = o.n[0];  // its wall (the research's measure of the body against it, TickPairLock)
            pick.plan.edgeN[1] = o.n[1];
            pick.plan.edgeD = o.d;
        }
    }
    // RE9's turn: its pick over RE6's wall (or nothing for "RE9 seul"), over RE6's tables and drops when cheaper.
    // The cycle's: from its turn on, the first that fits; without the cycle the cheapest.
    const Re9Pick* re9 = nullptr;
    if (cycled >= 0) {
        // Only the ones of its side (user, 2026-11-19: "you cycle RE9's wall executions in order but forget whether the Majini faces me or
        // not: facing me it played the one with its back to me, and the other way round"): facing player 1 (its body's front within 90
        // degrees of the way to him) the "front" pairs (the Majini turned 135-180 degrees from his facing), else the "back" ones.
        float bodyYaw = enemyYaw;
        BodyYaw(enemy, bodyYaw);
        const bool facesMe = std::fabs(std::remainder(bodyYaw - std::atan2(me[0] - at[0], me[2] - at[2]), 2.0f * kPi)) < kPi * 0.5f;
        // And among them the ones it plays barely turned (user: "cycle them, but keeping the enemy's placement coherent, not literally in
        // order"): its body within 70 degrees of the pair's way for it (its side's and its wall's: front, left, right), else the least turned
        // of its side within 100.
        const int base = cycled < 6 ? 0 : 6;
        const auto bodyTurn = [&](int v) {
            return std::fabs(std::remainder(bodyYaw - (picks[v].plan.yaw + kRe9WallPairs[v].yawDeg * kPi / 180.0f), 2.0f * kPi));
        };
        for (int k = 0; k < 6 && !re9; ++k) {
            const int v = base + (cycled - base + k) % 6;
            if (picks[v].move >= 0 && (std::fabs(kRe9WallPairs[v].yawDeg) > 90.0f) == facesMe && bodyTurn(v) <= 70.0f * kPi / 180.0f)
                re9 = &picks[v];
        }
        for (int v = base; v < base + 6 && !re9; ++v) {
            if (picks[v].move < 0 || (std::fabs(kRe9WallPairs[v].yawDeg) > 90.0f) != facesMe || bodyTurn(v) > 100.0f * kPi / 180.0f) continue;
            int least = v;
            for (int w = v + 1; w < base + 6; ++w)
                if (picks[w].move >= 0 && (std::fabs(kRe9WallPairs[w].yawDeg) > 90.0f) == facesMe && bodyTurn(w) < bodyTurn(least)) least = w;
            re9 = &picks[least];
        }
        if (!quiet)
            LOG("env executions: the Majini %s player 1: RE9's %s ones%s", facesMe ? "faces" : "turns its back to", facesMe ? "front" : "back",
                re9 ? "" : ", none fits its placement");
    } else {
        for (const Re9Pick& pick : picks)
            if (pick.move >= 0 && (!re9 || pick.cost < re9->cost)) re9 = &pick;
    }
    if (re9Turn && re9 && (best < 0 || bestIsWall || re9->cost < bestCost)) {
        best = re9->move;
        bestCost = re9->cost;
        plan = re9->plan;
        if (!quiet && cycled >= 0 && re9 != &picks[cycled])
            LOG("env executions: RE9's %s does not fit here, %s instead", kRe9WallPairs[cycled].id + 15, kCombat[best].name);
    } else if (re9Turn && style == 1 && bestIsWall) {
        best = -1;  // "RE9 seul": no RE9 one fits, no RE6 wall either
    }
    if (best < 0) return -1;
    plan.enemy = enemy;
    plan.move = best;
    const DWORD now = GetTickCount();
    plan.tick = now ? now : 1;
    g_envPlan = plan;
    if (!quiet) LOG("env executions: %s chosen on %08X (tolerance %.0f cm)", kCombat[best].name, static_cast<unsigned>(enemy), tolerance);
    return best;
}

// From a height: a Majini 70-140 cm above or under player 1 (on its feet), the ledge's face between them (swept from the lower one towards
// the other at 40 cm), each pair of that side placed as the walls' (its edge `obstacle` ahead of player 1's place), within the tolerance.
// `quiet`: no log (the prompt's check, every 100 ms).
int EnvHeightFor(uintptr_t p, float tolerance, int only, uintptr_t onlyEnemy, bool quiet) {
    float me[3]{};
    if (!p || !mem::SafeRead(reinterpret_cast<void*>(p + 0x30), me, sizeof(me))) return -1;
    constexpr float kPi = 3.14159265f;
    int best = -1;
    float bestCost = 1e9f;
    EnvPlan plan;
    for (uintptr_t e : actors::Enemies()) {
        int16_t health = 0;
        float at[3]{}, quat[4]{};
        // A staggered one unless "Exécutions d'une hauteur sans étourdir" (user, 2026-11-17, ticked by default: as before).
        if (!EnvFreeHeights() && !Re6Staggered(e)) continue;
        if ((onlyEnemy && e != onlyEnemy) || !IsMajiniEnemy(e) || !mem::Read(e + 0x1364, health) || health <= 0 || EnemyOnGround(e) ||
            !mem::SafeRead(reinterpret_cast<void*>(e + 0x30), at, sizeof(at)) || !mem::SafeRead(reinterpret_cast<void*>(e + 0x40), quat, sizeof(quat)))
            continue;
        const float dy = at[1] - me[1], h = std::fabs(dy), flat = std::hypot(at[0] - me[0], at[2] - me[2]);
        if (h < 70.0f || h > 140.0f || flat > 170.0f + tolerance) continue;
        const bool below = dy > 0.0f;  // player 1 below it
        const float* low = below ? me : at;
        const float* up = below ? at : me;
        EnvHit hit;
        if (!EnvProbe(low, std::atan2(up[0] - low[0], up[2] - low[2]), 40.0f, flat + 60.0f, 10.0f, hit) || std::fabs(hit.normal[1]) > 0.35f)
            continue;
        const float len = std::hypot(hit.normal[0], hit.normal[2]), sign = below ? 1.0f : -1.0f;  // towards player 1's side
        const float n[2] = { sign * hit.normal[0] / len, sign * hit.normal[2] / len };
        const float d = sign * (hit.d + hit.normal[1] * hit.point[1]) / len;
        const float distP = n[0] * me[0] + n[1] * me[2] + d, distE = n[0] * at[0] + n[1] * at[2] + d;
        if (distP < -15.0f || distE > 15.0f) continue;  // each on its own side of the face
        const float yaw = std::atan2(-n[0], -n[1]);
        const float l[2] = { std::cos(yaw), -std::sin(yaw) };
        const float el = (at[0] - me[0]) * l[0] + (at[2] - me[2]) * l[1];
        const float enemyYaw = 2.0f * std::atan2(quat[1], quat[3]);
        for (const EnvPairGeometry& g : kEnvPairs) {
            const int k = CombatIndex(g.id);
            if (g.kind != (below ? kEnvBelow : kEnvAbove) || k < 0 || (only >= 0 && k != only)) continue;
            float ahead = kRe6PairDistance, left = 0.0f;
            for (const Re6PairPlace& place : kRe6PairPlaces)
                if (std::strcmp(g.id, place.id) == 0) ahead = place.distance, left = place.left;
            // The J'avo kept where it is along the ledge (user: "the enemy must always be at the wall"), player 1 moved along it.
            const float vn = g.obstacle - ahead - distE, pn = g.obstacle - distP;
            const float s = -left;
            const float moveV = std::fabs(vn), moveP = std::hypot(pn, el + s);
            const float turn = std::fabs(std::remainder(enemyYaw - (g.behind ? yaw : yaw + kPi), 2.0f * kPi));
            const float cost = std::max(moveV, moveP) + turn / kPi * 40.0f;
            if (!quiet)
                LOG("env executions: %s: a ledge of %.0f cm, the Majini %.0f cm past its edge, player 1 %.0f cm before it: the Majini moved "
                    "%.0f cm, player 1 %.0f cm, turned %.0f deg", g.id + 22, h, -distE, distP, moveV, moveP, turn * 180.0f / kPi);
            if (std::max(moveV, moveP) > tolerance || cost >= bestCost) continue;
            const float q[2] = { at[0] + (g.obstacle - distE) * n[0], at[2] + (g.obstacle - distE) * n[1] };
            best = k;
            bestCost = cost;
            plan.enemy = e;
            plan.yaw = yaw;
            plan.height = h;
            plan.origin[0] = q[0] + s * l[0];
            plan.origin[1] = me[1];
            plan.origin[2] = q[1] + s * l[1];
        }
    }
    if (best < 0) return -1;
    plan.move = best;
    const DWORD now = GetTickCount();
    plan.tick = now ? now : 1;
    g_envPlan = plan;
    if (!quiet)
        LOG("env executions: %s chosen on %08X (a ledge of %.0f cm, tolerance %.0f cm)", kCombat[best].name, static_cast<unsigned>(plan.enemy),
            plan.height, tolerance);
    return best;
}

// The prompt (quick_knife.cpp: a crossing prompt taken as a melee prompt, on the attack key with "Corps à corps sur la touche de tir"):
// an execution from a height ready, checked every 100 ms.
std::atomic<bool> g_envHeightReady{ false };
// quick_knife.cpp's pad query hook (the game thread), every 100 ms: the plans the render thread's starts take (g_envWallCache: the
// staggered enemy nearest player 1 within 3 m; g_envHeightCache and the crossing prompt's g_envHeightReady).
// The drops' prompt (user, 2026-11-16: "the falls over a barrier and the kick into the void are like the executions from a height: in RE6
// a prompt as soon as one is ready, no stagger needed"): while one is ready on the Majini nearest player 1 (3 m) that is not staggered (a
// staggered one has its own prompts), the game's own melee prompt on it - sActionButton::Request (RVA 0x364480, thiscall on [RVA 0xDB1794],
// 19 arguments, as a stumble's head flash at VA 0xC0F123: player, 1, his pad, kind 0x19, 3, icon 0x101, type 0x49, 0, effect 0, 0 x4, the
// head flash's handler RVA 0x75DBA0, the enemy, 0, 0.0, the melee prompts' availability RVA 0x462530 - his line of sight to it -, the
// enemy) - released (RVA 0x364560, thiscall(button), as the enemies' actions release theirs at VA 0xBFEC20) once not ready for 300 ms. Its
// handler sets his target P+0x2DA4 and asks the head flash 0x32, which MeleeEnvExecution (swaps.cpp) turns into the execution. Only the
// game's own handler and callback in the button (no trainer code: a reload never leaves a pointer into the DLL there).
// Then the executions from a height too (user, 2026-11-17: "the pushes work with the prompt: do it for the eliminations from above and
// below - you replace the native climb and jump down prompts, so I cannot go up or down with an enemy near the edge; both possible, as
// in RE6"): kind 1, its press EnvHeightFor on its enemy; the crossing prompts left to the game (EnvHeightRequest, EnvCrossingPrompt).
struct DropPrompt {
    uintptr_t player = 0, enemy = 0, button = 0;
    ULONGLONG readyAt = 0;
    int kind = 0;  // 0 a drop (EnvExecutionFor), 1 from a height (EnvHeightFor)
    bool back = false;  // a Finisher's (kind 2): Back
};
DropPrompt g_dropPrompt;  // game thread
using PromptRequestFn = uintptr_t(__fastcall*)(void* self, void* edx, uintptr_t player, uint32_t a2, uint32_t pad, uint32_t kind, uint32_t a5,
                                               uint32_t icon, uint32_t type, uint32_t a8, uint32_t effect, uint32_t a10, uint32_t a11,
                                               uint32_t a12, uint32_t a13, uint32_t handler, uintptr_t target, uint32_t a16, float a17,
                                               uint32_t available, uintptr_t enemy);
using PromptReleaseFn = bool(__fastcall*)(void* self, void* edx, uintptr_t button);

uintptr_t ActionButtons() {
    uintptr_t buttons = 0;
    return mem::Read(reinterpret_cast<uintptr_t>(mem::Rva(0xDB1794)), buttons) ? buttons : 0;
}

// The enemy's own mark of a prompt for a player's slot, as the game sets it after its request (VA 0xC0F138: +0x1D8C + slot = 1, +0x1D90 +
// 4 slot = the type) and clears it at its release (VA 0xBFEC50: 0 and 0x100); the enemy's getter VA 0x7F27C0 reads it (user, 2026-11-16:
// "no prompt" - the button made without it never showed).
void CallPromptRelease(uintptr_t button) {
    const uintptr_t buttons = ActionButtons();
    if (!buttons) return;
    __try {
        reinterpret_cast<PromptReleaseFn>(mem::Rva(0x364560))(reinterpret_cast<void*>(buttons), nullptr, button);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

void MarkDropPrompt(uintptr_t enemy, uintptr_t p, bool on, uint32_t type = 0x49) {
    const int slot = actors::SlotOf(p);
    if (!enemy || slot < 0 || slot > 3) return;
    mem::Write<uint8_t>(enemy + 0x1D8C + slot, on ? 1 : 0);
    mem::Write<uint32_t>(enemy + 0x1D90 + 4u * slot, on ? type : 0x100u);
}

void ReleaseDropPrompt(const char* why) {
    if (g_dropPrompt.button) {
        // Its mark taken off unless the enemy has its own prompts now (staggered: the game's mark).
        bool alive = false;
        for (uintptr_t u : actors::Enemies()) alive = alive || u == g_dropPrompt.enemy;
        if (alive && !Re6Staggered(g_dropPrompt.enemy)) MarkDropPrompt(g_dropPrompt.enemy, g_dropPrompt.player, false);
        CallPromptRelease(g_dropPrompt.button);
        LOG("env executions: the %s prompt on %08X released (%s)", g_dropPrompt.kind == 2 ? "Finisher's" : g_dropPrompt.kind ? "height's" : "drop's",
            static_cast<unsigned>(g_dropPrompt.enemy), why);
    }
    g_dropPrompt = {};
}

// The button's pads mask (found 2026-11-16 comparing ours with a shown head flash: its 9th argument, +0x38 of the button, is an object
// whose +0x10 holds the pads allowed to use it - the game's 0x11 -; cActionButton::Update (VA 0xBC3185) reads only that and ands it
// with its callback's answer for +0xA, the offer's condition; ours had none, never offered). A block of our own, its +0x10 every pad
// (0x1F), never freed (plain data: a reload leaves nothing to run).
uintptr_t PadsMask() {
    static uintptr_t block = 0;
    if (!block) {
        if (void* m = VirtualAlloc(nullptr, 0x40, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE)) {
            std::memset(m, 0, 0x40);
            *reinterpret_cast<uint32_t*>(static_cast<uint8_t*>(m) + 0x10) = 0x1F;
            block = reinterpret_cast<uintptr_t>(m);
        }
    }
    return block;
}

// The heights' availability (user, 2026-11-17: "the melee prompts do not show for the executions from above and below" - made, never
// offered: the melee prompts' callback VA 0x862530, as its twin VA 0x862640, refuses a ray between the chests the ledge cuts): a game
// function answering yes (VA 0x446030: mov al, 1; ret - the button's update calls it cdecl, (player, pad, enemy), and cleans the stack),
// checked before each use; the offer's own conditions on the player stay, TickDropPrompt keeps the button while the execution is ready.
uint32_t HeightAvailability() {
    static const uint8_t kYes[] = { 0xB0, 0x01, 0xC3 };
    uint8_t* const at = mem::Rva(0x46030);
    return mem::IsGameCode(at, sizeof(kYes)) && std::memcmp(at, kYes, sizeof(kYes)) == 0 ? static_cast<uint32_t>(reinterpret_cast<uintptr_t>(at)) : 0;
}

uint32_t MeleePromptIconNow();  // quick_knife.cpp: the fire key's icon with "Corps à corps sur la touche de tir", else the action's
// Both the prompt and the crossing one (user, 2026-11-17: "the climb / jump down prompt goes when the attack one shows: I cannot choose
// climbing or attacking as in RE6"). The offer (VA 0x764990-0x7649CD) refuses a prompt whose keys (the table VA 0xF58BE8 by its icon)
// another holds (the manager's +0x2CC), and a first prompt of kind 0x19 holds them all (0xFF): ours of kind 0x1B (the game's Ground
// prompts', a melee prompt all the same), its icon the fire key's from the start with "Corps à corps sur la touche de tir" (the crossing
// on the action key beside it).
// RE9's axe counters' Majini: the Finisher Back when player 1 is behind it, held on its knees or rising (user, 2026-11-19: "on the axe it
// always offers the Finisher Front, never the Back when I come from behind": a held one was taken as facing him).
bool AxeFinisherBack(uintptr_t e, uintptr_t p) {
    const int i = AxeFinisherIndex(e);
    float yaw = 0.0f, hips[3]{}, me[3]{};
    if (i < 0 || !p || !BodyYaw(e, yaw) || !HipsWorld(e, hips) ||
        !mem::SafeRead(reinterpret_cast<void*>(p + 0x30), me, sizeof(me)))
        return false;
    float side = yaw - std::atan2(me[0] - hips[0], me[2] - hips[2]);
    while (side > 3.14159265f) side -= 6.2831853f;
    while (side < -3.14159265f) side += 6.2831853f;
    return std::fabs(side) > 3.14159265f / 2.0f;
}
// Player 1 behind a Majini (its pelvis's way against the way to him): its Leg Back's side rather than its Leg Front's.
bool BehindMajini(uintptr_t e, uintptr_t p) {
    float yaw = 0.0f, hips[3]{}, me[3]{};
    if (!p || !BodyYaw(e, yaw) || !HipsWorld(e, hips) || !mem::SafeRead(reinterpret_cast<void*>(p + 0x30), me, sizeof(me))) return false;
    float side = yaw - std::atan2(me[0] - hips[0], me[2] - hips[2]);
    while (side > 3.14159265f) side -= 6.2831853f;
    while (side < -3.14159265f) side += 6.2831853f;
    return std::fabs(side) > 3.14159265f / 2.0f;
}
bool DropPromptBack(uintptr_t p, uintptr_t enemy, int kind) {
    return kind == 2 && (AxeFinisherIndex(enemy) >= 0 ? AxeFinisherBack(enemy, p) : g_re9PinnedBack.load());
}

uintptr_t RequestDropPrompt(uintptr_t p, uintptr_t enemy, int kind) {
    const uintptr_t buttons = ActionButtons();
    uint8_t pad = 0;
    const uintptr_t mask = PadsMask();
    if (!buttons || !mask || !mem::Read(p + 0x2D9C, pad)) return 0;
    // RE9's Finisher (kind 2): the game's Finisher Front (type 0x4C, handler RVA 0x76CAC0) or Back (0x4B, RVA 0x76CA00; parry.cpp
    // kFinisherFrontPrompt), offered whatever the line of sight (its face against the wall).
    const bool back = DropPromptBack(p, enemy, kind);
    const uint32_t handler = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(mem::Rva(kind == 2 ? (back ? 0x76CA00 : 0x76CAC0) : 0x75DBA0)));
    const uint32_t type = kind == 2 ? (back ? 0x4B : 0x4C) : 0x49;
    const uint32_t available = kind >= 1 ? HeightAvailability() : static_cast<uint32_t>(reinterpret_cast<uintptr_t>(mem::Rva(0x462530)));
    if (!available) return 0;
    __try {
        return reinterpret_cast<PromptRequestFn>(mem::Rva(0x364480))(reinterpret_cast<void*>(buttons), nullptr, p, 1, pad, 0x1B, 3,
                                                                     0x100 | (MeleePromptIconNow() & 0xFF), type,
                                                                     0, static_cast<uint32_t>(mask), 0, 0, 0, 0, handler, enemy, 0, 0.0f,
                                                                     available, enemy);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

// EnvExecTick (game thread, g_envLock held): the prompt kept on the enemy a drop's (with "sans étourdir") or a height's (with its own)
// execution is ready for, never on a staggered one (its own prompts).
void TickDropPrompt(uintptr_t p) {
    if (!actors::InGame()) {  // the level's buttons gone with it: forgotten, not released
        g_dropPrompt = {};
        return;
    }
    uintptr_t want = 0;
    int kind = 0;
    float tolerance = 0.0f;
    // RE9's pinned Majini (TickThrown): its Finisher while it is held and player 1 free and near it as the game's own Finishers (user,
    // 2026-11-18: "the Finisher prompt is not tied to the enemy: going away it stays on the screen; far from the enemy it should not
    // show, as every finisher") - within kRe9FinisherReach of its hips (its unit is away from its body while the pinned loop plays).
    if (const uintptr_t pinned = g_re9Pinned.load();
        p && !g_active.move && pinned && pinned == g_standingPair.load() && !g_re9FinisherAsked.load() &&
        static_cast<int32_t>(GetTickCount() - g_re9PinnedTick.load()) < static_cast<int32_t>(Re9PinnedHoldMs())) {
        float me[3]{}, hips[3]{};
        if (mem::SafeRead(reinterpret_cast<void*>(p + 0x30), me, sizeof(me)) && HipsWorld(pinned, hips) &&
            std::hypot(hips[0] - me[0], hips[2] - me[2]) < kRe9FinisherReach && std::fabs(hips[1] - me[1]) < 140.0f) {
            want = pinned;
            kind = 2;
        }
    }
    if (!want && p && !g_active.move) {  // RE9's axe counters' held Majini: the nearest within reach
        float me[3]{}, best = kRe9FinisherReach;
        if (mem::SafeRead(reinterpret_cast<void*>(p + 0x30), me, sizeof(me)))
            for (const AxeHeld& h : g_axeHeld) {
                float hips[3]{};
                const uintptr_t e = h.unit.load();
                if (!e || !HipsWorld(e, hips) || std::fabs(hips[1] - me[1]) >= 140.0f) continue;
                const float d = std::hypot(hips[0] - me[0], hips[2] - me[2]);
                if (d < best) best = d, want = e, kind = 2;
            }
    }
    if (!want && p && !g_active.move && EnvFreeDrops() && EnvWallTolerance(tolerance)) {
        float at[3]{};
        const uintptr_t e = NearestEnemy(p, 300.0f, at);
        if (e && !Re6Staggered(e) && EnvExecutionFor(p, e, -1, tolerance, true) >= 0 && g_envPlan.ledge) want = e;
    }
    if (!want && p && !g_active.move && EnvFreeHeights() && EnvHeightTolerance(tolerance) && EnvHeightFor(p, tolerance, -1, 0, true) >= 0 &&
        g_envPlan.enemy && !Re6Staggered(g_envPlan.enemy)) {
        want = g_envPlan.enemy;
        kind = 1;
    }
    const ULONGLONG now = GetTickCount64();
    if (want) g_dropPrompt.readyAt = now;
    if (g_dropPrompt.button && (g_dropPrompt.player != p || (want && (want != g_dropPrompt.enemy || kind != g_dropPrompt.kind))))
        ReleaseDropPrompt(want ? "another enemy" : "player 1 changed");
    else if (g_dropPrompt.button && !want && now - g_dropPrompt.readyAt > 300)
        ReleaseDropPrompt("no longer ready");
    // A rising Majini's side changed (player 1 went round it): its prompt made again (Front / Back).
    const bool back = want && DropPromptBack(p, want, kind);
    if (g_dropPrompt.button && want == g_dropPrompt.enemy && kind == g_dropPrompt.kind && back != g_dropPrompt.back)
        ReleaseDropPrompt("its side changed");
    if (want && !g_dropPrompt.button) {
        const uintptr_t button = RequestDropPrompt(p, want, kind);
        if (button) {
            MarkDropPrompt(want, p, true, kind == 2 ? (back ? 0x4Bu : 0x4Cu) : 0x49u);
            g_dropPrompt.player = p;
            g_dropPrompt.enemy = want;
            g_dropPrompt.button = button;
            g_dropPrompt.readyAt = now;
            g_dropPrompt.kind = kind;
            g_dropPrompt.back = back;
            LOG("env executions: the %s prompt on %08X (button %08X)", kind == 2 ? "Finisher's" : kind ? "height's" : "drop's", static_cast<unsigned>(want),
                static_cast<unsigned>(button));
        }
    }
}

std::atomic<bool> g_envScanAsked{ false };  // "Tester la détection du décor": a scan round player 1 at the next check
bool PlayEnvExecution(uintptr_t target);  // below
void EnvExecTick() {
    static ULONGLONG next = 0;
    const ULONGLONG now = GetTickCount64();
    if (now < next) return;
    next = now + 100;
    const uintptr_t p = actors::InGame() ? actors::Player(0) : 0;
    float me[3]{};
    if (g_envScanAsked.exchange(false) && p && mem::SafeRead(reinterpret_cast<void*>(p + 0x30), me, sizeof(me))) {
        const float from[3] = { 0.0f, 200.0f, 0.0f }, to[3] = { 0.0f, -50.0f, 0.0f }, away[3] = { me[0] + 1e5f, me[1], me[2] };
        EnvHit hit;
        const bool met = EnvSweep(me, 0.0f, from, to, 3.0f, hit);
        LOG("env scan: down from 2 m over player 1 (%.1f %.1f %.1f): %s, point y %.1f, normal (%.2f %.2f %.2f), flags %X", me[0], me[1], me[2],
            met ? "met" : "nothing", hit.point[1], hit.normal[0], hit.normal[1], hit.normal[2], hit.flags);
        EnvObstacle found[16];
        const int count = FindEnvObstacles(me, away, 300.0f, found, 16);
        for (int i = 0; i < count; ++i)
            LOG("env scan: %s %.0f cm away, way %.0f deg, its top %.0f cm (bits: the game's sweep %X, low %X, high %X; its inside point %.0f cm)",
                found[i].barrier ? "a barrier over a drop" : found[i].ledge ? "a drop's edge" : found[i].wall ? "a wall" : "a low obstacle",
                found[i].dist, std::atan2(-found[i].n[0], -found[i].n[1]) * 57.2958f, found[i].top, found[i].bits, found[i].lowBits, found[i].highBits,
                found[i].below);
        LOG("env scan: %d obstacle(s) within 3 m", count);
    }
    float tolerance = 0.0f, at[3]{};
    std::lock_guard<std::mutex> guard(g_envLock);
    const EnvPlan kept = g_envPlan;  // a pressed prompt's plan is not overwritten by the checks
    g_envWallCache = {};
    if (p && EnvWallTolerance(tolerance) && !g_active.move) {
        const uintptr_t e = NearestEnemy(p, 300.0f, at);
        if (e && Re6Staggered(e) && EnvExecutionFor(p, e, -1, tolerance, true) >= 0) g_envWallCache = g_envPlan;
    }
    TickDropPrompt(p);
    g_envHeightCache = {};
    const bool ready = p && EnvHeightTolerance(tolerance) && !g_active.move && EnvHeightFor(p, tolerance, -1, 0, true) >= 0;
    if (ready) g_envHeightCache = g_envPlan;
    g_envPlan = kept;
    (void)ready;
    g_envHeightReady = false;  // the crossing prompts stay the game's (user, 2026-11-17): the height's own prompt instead (TickDropPrompt)
}

// swaps.cpp's MeleeEnvExecution (game thread): the enemy of the drop's prompt, 0 none.
uintptr_t DropPromptEnemy() { return g_dropPrompt.button ? g_dropPrompt.enemy : 0; }
bool PlayEnvExecution(uintptr_t target);  // below
bool PlayEnvHeightExecutionOn(uintptr_t target);  // below
// swaps.cpp's MeleeEnvExecution: the prompt's press, its execution on its enemy (game thread).
bool PlayPromptExecution(uintptr_t enemy) {
    return g_dropPrompt.kind == 1 ? PlayEnvHeightExecutionOn(enemy) : PlayEnvExecution(enemy);
}
// swaps.cpp (the melee prompts' requests, game thread): RE9's Finisher pressed on its pinned Majini (or any melee prompt on an enemy in
// finisher position): it is let go (TickThrown) and true - the request left to the game (its Finisher, or its swap), no execution nor
// steal in its place.
// knife.cpp's enemy OnHit (game thread), before the hit is applied: a pinned Majini let go for it.
bool Re9PinnedHit(uintptr_t enemy) { return SettlePinned(enemy, "a hit"); }
bool Re9FinisherPress(uintptr_t target) {
    if (AxeFinisherIndex(target) >= 0 || (!target && g_dropPrompt.kind == 2 && g_dropPrompt.button && AxeFinisherIndex(g_dropPrompt.enemy) >= 0))
        return true;  // RE9's axe counter's held / rising Majini: its Finisher (the game's request, or its knife / axe finisher)
    const uintptr_t pinned = g_re9Pinned.load();
    if (!pinned || !Re9PinnedNow(pinned)) return false;
    const bool prompt = g_dropPrompt.kind == 2 && g_dropPrompt.button && g_dropPrompt.enemy == pinned;
    if (target != pinned && !(prompt && !target)) return false;
    if (!g_re9FinisherAsked.load() && pinned == g_standingPair.load()) {
        const DWORD now = GetTickCount();
        g_re9PressTick = now ? now : 1;
        g_re9FinisherAsked = pinned;
        LOG("env executions: the Finisher pressed on the pinned %08X: the game's request let through", static_cast<unsigned>(pinned));
    }
    return true;
}

int EnvCachedWall(uintptr_t enemy) {
    std::lock_guard<std::mutex> guard(g_envLock);
    if (!enemy || g_envWallCache.enemy != enemy || g_envWallCache.move < 0 || GetTickCount() - g_envWallCache.tick > 400) return -1;
    g_envPlan = g_envWallCache;
    const DWORD now = GetTickCount();
    g_envPlan.tick = now ? now : 1;
    return g_envPlan.move;
}

void RequestCombatMove(int k, uintptr_t target);  // below

// swaps.cpp: a crossing prompt pressed (climb up 0x2B, jump down 0x2A / 0x2C) - the execution from a height it allows, at the next frame.
bool PlayEnvHeightExecution() {
    const uintptr_t p = actors::InGame() ? actors::Player(0) : 0;
    float tolerance = 0.0f;
    if (!p || !EnvHeightTolerance(tolerance)) return false;
    std::lock_guard<std::mutex> guard(g_envLock);
    const int k = EnvHeightFor(p, tolerance, -1, 0, false);
    if (k < 0) return false;
    RequestCombatMove(k, g_envPlan.enemy);
    return true;
}

// swaps.cpp: a staggered enemy's prompt pressed - its execution against an obstacle near it, at the next frame; false: none in reach.
bool PlayEnvExecution(uintptr_t target) {
    const uintptr_t p = actors::InGame() ? actors::Player(0) : 0;
    std::lock_guard<std::mutex> guard(g_envLock);
    const int k = EnvExecutionFor(p, target);
    if (k < 0) return false;
    RequestCombatMove(k, target);
    return true;
}
// swaps.cpp: an execution from a height on that enemy (its prompt, or a staggered one's own prompts), at the next frame.
bool PlayEnvHeightExecutionOn(uintptr_t target) {
    const uintptr_t p = actors::InGame() ? actors::Player(0) : 0;
    float tolerance = 0.0f;
    if (!p || !target || !EnvHeightTolerance(tolerance)) return false;
    std::lock_guard<std::mutex> guard(g_envLock);
    const int k = EnvHeightFor(p, tolerance, -1, target, false);
    if (k < 0) return false;
    RequestCombatMove(k, target);
    return true;
}
// swaps.cpp's weapon steal: the same with a wider tolerance first (an armed Majini near a wall, a table, a barrier or a drop).
bool PlayEnvExecutionWide(uintptr_t target, float tolerance) {
    const uintptr_t p = actors::InGame() ? actors::Player(0) : 0;
    std::lock_guard<std::mutex> guard(g_envLock);
    const int k = EnvExecutionFor(p, target, -1, tolerance, false);
    if (k < 0) return false;
    RequestCombatMove(k, target);
    return true;
}

// StartCombatMove: player 1 put at the pair's place, turned to its obstacle (`from`: where he stood). The plan of the prompt (fresh), else
// one made now for that move (its free melee shortcut: any distance); none: played where he stands.
bool AlignPlayerToObstacle(uintptr_t p, uintptr_t e, int k, float (&from)[3]) {
    const EnvPairGeometry* g = EnvGeometryOf(k);
    const Re9WallPair* re9 = Re9WallOf(kCombat[k].id);
    if ((!g && !re9) || !mem::SafeRead(reinterpret_cast<void*>(p + 0x30), from, sizeof(from))) return false;
    const bool height = g && (g->kind == kEnvBelow || g->kind == kEnvAbove);
    std::lock_guard<std::mutex> guard(g_envLock);
    const bool fresh = g_envPlan.enemy == e && g_envPlan.move == k && GetTickCount() - g_envPlan.tick < 1500;
    // A free melee shortcut: the game thread's last check, if it chose that move on that enemy (no probe from this render thread).
    const EnvPlan& cached = height ? g_envHeightCache : g_envWallCache;
    if (!fresh && cached.enemy == e && cached.move == k && GetTickCount() - cached.tick < 400) g_envPlan = cached;
    else if (!fresh) {
        LOG("wesker moves: %s: no obstacle found, played where he stands", kCombat[k].name);
        return false;
    }
    const float yaw = g_envPlan.yaw;
    const float place[3] = { g_envPlan.origin[0], from[1], g_envPlan.origin[2] };
    const float quat[4] = { 0.0f, std::sin(yaw * 0.5f), 0.0f, std::cos(yaw * 0.5f) };
    mem::SafeWrite(reinterpret_cast<void*>(p + 0x30), place, sizeof(place));
    mem::SafeWrite(reinterpret_cast<void*>(p + 0x40), quat, sizeof(quat));
    mem::Write(p + 0x2A10, yaw);
    mem::Write(p + 0x1024, yaw);
    g_envPlan.enemy = 0;
    // A wall execution played: RE9's cycle on past the one played (only when it was its turn: one that did not fit stays next), the mix drawn
    // again.
    if (re9 || (g && g->kind == kEnvWall)) {
        if (re9) {
            const int v = static_cast<int>(re9 - kRe9WallPairs);
            std::atomic<int>& cycle = v < 6 ? g_re9StampNext : g_re9KickNext;
            const int next = (v % 6 + 1) % 6;  // on after the one played (the first that fitted from its turn)
            cycle = next;
            if (v < 6 && e == g_re9Pinned.load()) g_re9Pinned = 0;  // its finisher
            LOG("wesker moves: RE9's wall %s %d / 6 played (%s), next %d", v < 6 ? "stamp" : "kick", v % 6 + 1, kCombat[k].name, next + 1);
        }
        g_wallMixRe9 = (GetTickCount() ^ (GetTickCount() >> 7)) & 1;
    }
    return true;
}

bool StartCombatMove(int k, uintptr_t forced, bool chained) {
    const int asked = k;
    k = RandomKickVariant(k);  // a kick group's row: one of its animations at random
    // Tuned by the group's row when the row drew it, else by its own line (user, 2026-12-01).
    if (k >= 0 && k < static_cast<int>(std::size(kCombat))) {
        bool row = false;
        for (const char* r : kKickGroups) row = row || (asked >= 0 && asked < static_cast<int>(std::size(kCombat)) && std::strcmp(kCombat[asked].id, r) == 0);
        g_startTuning = row ? kCombat[asked].id : kCombat[k].id;
        g_startTuningMove = k;
    }
    // "Endurance" (stamina.cpp): a move of the player's own (not the throw's catch nor a parry's riposte) costs it.
    const bool own = !chained && !forced;
    // RE6's dodges (its bank: the dodges, the slide, the ground's rolls and back dash, the getups) even while the red arc fills, but in
    // strict mode (StaminaAllowsRe6Dodge).
    const bool re6Dodge = k >= 0 && k < static_cast<int>(std::size(kCombat)) && kCombat[k].bank == kRe6EvadeBank;
    if (own && !(re6Dodge ? StaminaAllowsRe6Dodge() : StaminaAllows())) return false;
    // A series' second blow pays too (user, 2026-11-12: "every series blow must have its stamina"): chained, it is refused without stamina.
    const bool seriesNext = chained && !forced && k >= 0 && k < static_cast<int>(std::size(kCombat)) && Re6SeriesMove(k);
    if (seriesNext && !StaminaAllows()) return false;
    if (k < 0 || k >= static_cast<int>(std::size(kCombat))) return false;
    // `chained`: from a move of his in progress (his carrier action is not "free").
    // A riposte right after a parry cut his move (CutMoveForParry): from the cut move's carrier action too (its end not yet taken).
    const DWORD cut = g_parryCut.load();
    const bool afterCut = cut && static_cast<int32_t>(GetTickCount() - cut) < 500;
    const uintptr_t p = chained ? (actors::InGame() ? actors::Player(0) : 0) : FreePlayer1(afterCut);
    // Never aboard a vehicle, chained too (2026-11-20: the knife escape, a chained move, played in the truck took Chris off its turret).
    if (!p || !actors::OnFoot(p)) return false;
    if (afterCut) g_parryCut = 0;
    float at[3]{};
    const CombatMove& move = kCombat[k];
    g_throwOther = 0;
    const bool lock = move.lock || (Re6SeriesMove(k) && g_re6SeriesAim.load(std::memory_order_relaxed));
    const uintptr_t target = forced ? forced : lock ? NearestEnemy(p, 300.0f, at, ThrowMove(k) || move.victim >= 0) : 0;
    // RE6's counter instead of Jill's or Josh's throw on a leaping enemy (LeapEnemy; the parries' ripostes and the melee swaps come
    // here too), the two-handed weapon's variant with one in hand.
    // Jake's Ground: its face-down variant on an enemy lying face down (user, 2026-11-10: "he still grabs it by the head" - logged: the
    // variant never started, LyingFaceDown's pelvis test failing): its pelvis's front pointing down at all, its hips under 45 cm
    // (DownFaceDown).
    if (k == kRe6JakeGround && target && DownFaceDown(target)) {
        if (own) SpendForMove(k);
        return StartCombatMove(kRe6JakeGroundBelly, target, true);
    }
    // Every throw and every RE6 counter too (user, 2026-11-15: "on dogs, spider and flying parasites and lickers, every throw or RE6
    // parry must become RE6's counter against leaping enemies, or its two-handed one with a two-handed weapon: I just did Leon's RE4 suplex
    // on a licker"): a pair's move (suplexes, neck breaks, escapes, RE6's special counters), a throw, an RE6 counter or the sweep.
    // Never Leon's knife escapes (user, 2026-11-16: the dog's knife escape on a licker's pounce became RE6's counter): their pair is made
    // for the grabber.
    const bool knifeEscape = std::strncmp(move.id, "melee.free_leon_r_escape_knife", 30) == 0 || std::strncmp(move.id, "melee.free_re9_axe_escape", 25) == 0;
    const bool leapSwap = k != kRe6CounterMove && k != kRe6CounterLongMove && !knifeEscape &&
                          (k == kThrowMove || k == kThrow2Move || k == kJoshCounterMove || move.victim >= 0 ||
                           move.reaction == Reaction::Thrown || Re6CounterMove(k) || k == kRe6Sweep);
    if (leapSwap && target && LeapEnemy(target)) {
        const int counter = Re6WeaponTwoHanded(p) ? kRe6CounterLongMove : kRe6CounterMove;
        LOG("wesker moves: %s on the leaping %s %08X: %s instead", move.name, UnitClassName(target), static_cast<unsigned>(target),
            kCombat[counter].name);
        if (own) SpendForMove(k);
        return StartCombatMove(counter, target, true);
    }
    if (forced && !mem::SafeRead(reinterpret_cast<void*>(forced + 0x30), at, sizeof(at))) return false;
    if (forced && g_faceOverride) {  // the back escape's throw: the side its body is on (its origin is player 1's)
        at[0] = g_facePoint[0];
        at[2] = g_facePoint[2];
    }
    if (k == kThrowMove && target && IsJillUnit(target)) {
        float pos[3]{};
        int16_t health = 0;
        if (!mem::SafeRead(reinterpret_cast<void*>(p + 0x30), pos, sizeof(pos))) return false;
        const float yaw = std::atan2(pos[0] - at[0], pos[2] - at[2]);
        const float quat[4] = { 0.0f, std::sin(yaw * 0.5f), 0.0f, std::cos(yaw * 0.5f) };
        mem::SafeWrite(reinterpret_cast<void*>(target + 0x40), quat, sizeof(quat));
        EnsureCommonEffectsHook();
        EnsureGrabRefusalHook();
        const int caught = IsClass(target, kJillVtable) ? 0x27 : JillAction(target, "Caught");
        if (caught < 0 || !RequestEnemy(target, static_cast<uint32_t>(caught), p)) {
            LOG("wesker moves: Jill (%s) refused Caught %X", UnitClassName(target), caught);
            return false;
        }
        mem::Read(target + 0x1364, health);
        LOG("wesker moves: Jill caught by player 1 (health %d)", health);
        g_caught = target;
        g_caughtStart = GetTickCount();
        g_caughtPlayed = false;
        g_invulnerable = true;
        if (own) StaminaSpend();
        return true;
    }
    if (target && move.behind) {
        // His back to the enemy: facing the point opposite to it.
        float pos[3]{};
        if (mem::SafeRead(reinterpret_cast<void*>(p + 0x30), pos, sizeof(pos))) {
            const float away[3] = { 2.0f * pos[0] - at[0], at[1], 2.0f * pos[2] - at[2] };
            FacePlayerTowards(p, away);
        }
    } else if (target) {
        FacePlayerTowards(p, at);
    }
    EnsureCommonEffectsHook();
    if (!EnsureGrabRefusalHook()) LOG("wesker moves: no grab hook, player 1 may be grabbed during the move");
    // The whole-body slide with a two-handed weapon: RE6's ArA C9 upper body (re6_evade.lmt 50; user, 2026-11-09).
    // The slide's half-turn too (51: one hand, 52 two hands, 53 the knife, 54 grenades and items); the knife's and items' slides 57 / 58.
    uint16_t played = move.index;
    if (move.bank == kRe6EvadeBank && (move.index == 4 || move.index == kRe6SlideTurn)) {
        const bool turn = move.index == kRe6SlideTurn;
        const int heldPose = Re6HeldPoseSlot(p);
        if (heldPose == 28) played = turn ? static_cast<uint16_t>(kRe6SlideTurn + 2) : kRe6SlideKnife;
        else if (heldPose) played = turn ? static_cast<uint16_t>(kRe6SlideTurn + 3) : kRe6SlideItem;
        else if (Re6WeaponTwoHanded(p)) played = turn ? static_cast<uint16_t>(kRe6SlideTurn + 1) : kRe6SlideLong;
    }
    if (!PlayWeskerMove(move.bank, played, g_moveBeginOverride >= 0.0f ? g_moveBeginOverride : move.begin)) return false;
    // RE6's knife counter / throat cut, Leon's knife escape and perfect parry (the sheath's knife only): the knife in hand.
    if (KnifeInHandMove(move.id)) {
        // The perfect parry (the knife parry's riposte): the knife of the press - the sheath's from its aim, the inventory's in hand from
        // the normal aim (parry.cpp ParryFromInventoryKnife).
        const bool axe = std::strncmp(move.id, "melee.free_re9_axe_parry", 24) == 0;
        const bool parry = std::strcmp(move.id, kPerfectParryId) == 0 || axe;
        KnifeIntoHand(p, !parry && std::strcmp(move.id, "melee.free_knife_repair_anim") != 0,
                      axe ? g_axeCounterSheath.load() : parry && !ParryFromInventoryKnife());
    }
    if (ReverseGripMove(move.id) || Re4rDecapMove(move.id) || std::strncmp(move.id, "melee.free_re9_axe_", 19) == 0)
        EnsureAttachedMatrixHook();  // (RE9's axe moves: the axe held as Leon holds it, player.cpp AxeGripNow)
    if (move.bank == kRe6MeleeBank) {  // RE6's weapon joint for the moves that move it
        LoadWeaponJoints();
        if (WeaponJointFor(move.index)) EnsureAttachedMatrixHook();
    }
    if (move.damage == 0 && !ThrowMove(k) && k != kThrow2Move && !(chained && move.bank == kRe6EvadeBank) && k != kKnifeRepairMove)
        PlayMoveGrunt(p);  // a dodge: his effort at its start (not RE6's getups, which follow one; not the knife's sharpening: user, 2026-11-17)
    // An RE4 pair on a Majini (the suplex, the neck break): its side of the pair from player 1's origin and yaw (the
    // pair's convention: its motion carries its place in front of him), through BackHoldDmg 0x9C as Jill's throw (its
    // motion 0x604 / 0x640 replaced by the SetMotion hook, collision off, contacts dropped, his speed); damage in the
    // move's window, a lethal one once it lies (ReleaseThrown: dead face up or down as it lies).
    // The big ones (user, 2026-10-31: "not on the big enemies: the same principle as Jill's throw"): the Executioner, the
    // chainsaw Majini, the Reaper... through their Dmg action carrying the pair's side (the puppet path of Jill's throw),
    // straight to their getup after it.
    bool paired = false;
    const bool pairMajini = move.victim >= 0 && target && IsMajiniEnemy(target);
    // The licker's side of the dog's escape on a licker only (kLickerPuppet); on another beast that pair has no side.
    const bool lickerSide = move.victim == kLickerDogSide;
    const bool licker = target && IsClass(target, kLickerPuppet.vtable);
    // A dog: the dog's own side (slot 26) of the same escape (2026-11-16).
    const bool dog = lickerSide && IsDogUnit(target);
    const int victimSlot = dog ? kDogDogSide : move.victim;
    const PuppetClass* const pairPuppet =
        move.victim >= 0 && target && !pairMajini && std::strcmp(move.id, "melee.free_leon_r_escape_knife") != 0 && (!lickerSide || licker || dog)
            ? (lickerSide ? (dog ? DogPuppet(target) : &kLickerPuppet) : PuppetClassOf(target))
            : nullptr;
    if (pairMajini || (pairPuppet && EnsureEnemyActionHook())) {
        uint8_t hand = 0;
        g_pairMirror = mem::Read(p + 0x1AF9, hand) && hand == 1;  // a left-handed player 1: the pair mirrored
        // RE6's special counters: mirrored when the Majini holds its weapon in its left hand (its item +0x1C = 13), whatever player 1's hand.
        g_flipPlayerMirror = false;
        if (std::strcmp(move.id, "melee.free_re6_common_machete_counter") == 0 || std::strcmp(move.id, "melee.free_re6_common_gun_counter") == 0 ||
            std::strcmp(move.id, "melee.free_re6_common_club_counter_1") == 0 || std::strcmp(move.id, "melee.free_re6_common_club_counter_2") == 0 ||
            std::strcmp(move.id, "melee.free_re6_common_weapon_steal") == 0) {
            uintptr_t weapon = 0;
            uint32_t joint = 0;
            const bool left = mem::Read(target + 0x1B6C, weapon) && weapon && mem::Read(weapon + 0x1C, joint) && joint == 13;
            g_flipPlayerMirror = left != g_pairMirror.load();
            g_pairMirror = left;
            LOG("wesker moves: %s on a Majini holding its weapon in its %s hand%s", move.name, left ? "left" : "right",
                g_flipPlayerMirror ? ": player 1's motion mirrored for it" : "");
        }
        // RE9's pinned survivor (held against its wall, its unit at the kick's place, its frames rewound by TickThrown): let go first - its
        // unit under its body, turned to it - so that the new pair is placed from its body and nothing fights it (user, 2026-11-19: "the
        // standing front knife finisher against the wall: the Majini teleports aside").
        // RE9's axe counter's held Majini (TickAxeHeld): the new pair takes it (its unit is under its body already); the others stay held.
        // RE9's axe counter against a long weapon (user, 2026-11-19: "put the enemy's weapon in its left hand: the counter blocks the left
        // hand"): from the pair's start, while it holds it.
        if (pairMajini && std::strcmp(move.id, "melee.free_re9_axe_parry_long") == 0) {
            uintptr_t weapon = 0;
            const bool left = mem::Read(target + 0x1B6C, weapon) && weapon && SetEnemyWeaponLeft(target, weapon);
            LOG("wesker moves: %08X's long weapon %08X %s", static_cast<unsigned>(target), static_cast<unsigned>(weapon),
                left ? "in its left hand" : "left in its hand");
        }
        if (AxeFinisherIndex(target) >= 0) {
            DropAxeHeld(target);
            LOG("wesker moves: %s on %08X held by RE9's axe counter", move.name, static_cast<unsigned>(target));
        }
        if (pairMajini && Re4rDecapMove(move.id) && target == g_re9Pinned.load()) {
            const bool settled = SettlePinned(target, "a trainer pair on it");
            g_pairLockDrop = 0;  // the new pair's lock replaces the old one below
            g_re9Pinned = 0;
            g_re9FinisherAsked = 0;
            LOG("wesker moves: %s on RE9's pinned %08X: %s", move.name, static_cast<unsigned>(target), settled ? "let go first" : "no longer held");
        }
        if (pairMajini) AlignPlayerToLying(p, target, move);  // Jake's Grounds: player 1 to the Majini, not the other way
        if (pairMajini) AlignPlayerToRe4rGround(p, target, move);  // RE4 Remake's knife Grounds: the same
        if (pairMajini || pairPuppet) AlignPlayerToStanding(p, target, move);  // Leon's front escape (Mendez's on the Executioner): the same
        // An environmental execution: player 1 put at the pair's place and turned to the obstacle for the setup below, then given back his
        // place (the lock slides both units there over the first frames).
        float envFrom[3]{}, envEnemy[3]{};
        const bool env = pairMajini && mem::SafeRead(reinterpret_cast<void*>(target + 0x30), envEnemy, sizeof(envEnemy)) &&
                         AlignPlayerToObstacle(p, target, k, envFrom);
        const uint32_t victim = PairSideMotion(target, victimSlot);
        float pos[3]{}, quat[4]{};
        if (victim && mem::SafeRead(reinterpret_cast<void*>(p + 0x30), pos, sizeof(pos)) &&
            mem::SafeRead(reinterpret_cast<void*>(p + 0x40), quat, sizeof(quat))) {
            const uintptr_t previous = g_thrownUnit.load(std::memory_order_relaxed);
            if (previous && previous != target) {
                bool alive = false;
                for (uintptr_t u : actors::Enemies()) alive = alive || u == previous;
                ReleaseThrown(alive);
            }
            CollisionOff(target);
            if (previous != target && !mem::Read(target + actors::off::Speed, g_thrownSpeed)) g_thrownSpeed = 0.0f;
            if (!EnsurePlayerContactHook()) LOG("wesker moves: no contact hook, the enemy will push player 1");
            // The finishers (RE4 Remake's knife ones, RE9's axe ones, the gun finishers; user, 2026-11-19: "sometimes right, sometimes shifted"
            // - logged: the victim's unit 32-47 cm off its place all along, the game's collision sweep from its last place 1.5-2 m away
            // stopped against player 1 or the scenery): moved with its last places (PlaceUnit), no sweep; so does the lock every frame.
            const bool heldPair = Re4rDecapMove(move.id) || GunFinisherShotFrame(move.id) >= 0.0f;
            if (heldPair) PlaceUnit(target, pos);
            else mem::SafeWrite(reinterpret_cast<void*>(target + 0x30), pos, sizeof(pos));
            // Josh's victim side is made facing him (the game's melee target faces the player: P+0x2E20 = yaw + pi).
            const bool facing = move.victim >= kJoshPairVictim;
            // An RE6 Leg Back takes its enemy from behind (user, 2026-11-10: Chris's RE6 Leg Back; RE5's Leg Backs are from behind too): its
            // back to him, not facing him.
            // Jake's Ground on a Majini lying on its belly too (user, 2026-11-10: "Chris places himself at its head when he must be at its legs
            // as in the face-up one, turned the other way"; its side PeA 4E drags it -z where the face-up one's 4C drags it +z).
            const bool fromBehind = move.victim >= kRe6PairVictim && (std::strstr(move.id, "leg_back") != nullptr ||
                                                                      std::strstr(move.id, "throat_cut") != nullptr ||
                                                                      std::strcmp(move.id, "melee.free_re6_jake_ground_belly") == 0 ||
                                                                      // The armed-zombie pairs are made in player 1's own frame (their victim
                                                                      // side starts 1.2 m ahead, turned 180 degrees by its root: user, 2026-11-10,
                                                                      // "the enemy teleports 2 m behind Chris"): his yaw, not turned to him.
                                                                      std::strncmp(move.id, "melee.free_re6_common_club_counter", 34) == 0 ||
                                                                      std::strcmp(move.id, "melee.free_re6_common_weapon_steal") == 0 ||
                                                                      // the table from the front: the J'avo's back to him (recorded)
                                                                      std::strcmp(move.id, "melee.free_re6_common_env_table_front") == 0 ||
                                                                      std::strcmp(move.id, "melee.free_re6_common_env_below_behind") == 0 ||
                                                                      // the push over a barrier, its back to him (AcA 4A; user, 2026-11-18:
                                                                      // "the enemy just fell the wrong way" - made facing him, its side carried it
                                                                      // 2 m back into the room)
                                                                      std::strcmp(move.id, "melee.free_re6_common_env_barrier_behind") == 0 ||
                                                                      std::strcmp(move.id, "melee.free_re6_common_env_above_behind") == 0);
            const float facingYaw = 2.0f * std::atan2(quat[1], quat[3]) + (facing && !fromBehind ? 3.14159265f : 0.0f);
            const float victimQuat[4] = { 0.0f, std::sin(facingYaw * 0.5f), 0.0f, std::cos(facingYaw * 0.5f) };
            // RE6's sides start at their own origin: the enemy kRe6PairDistance in front of him (its offset kept by the lock).
            float origin[3] = { pos[0], pos[1], pos[2] };
            if (const float nearer = move.victim < kJoshPairVictim ? Re4PairNearerCm(victimSlot) : 0.0f;
                nearer != 0.0f || (move.victim < kJoshPairVictim && Re4PairLeftCm(victimSlot) != 0.0f)) {
                const float yaw = 2.0f * std::atan2(quat[1], quat[3]);
                // and to his left (a root's +x is its left: (cos, -sin) in the world), mirrored with the pair
                const float left = Re4PairLeftCm(victimSlot) * (g_pairMirror.load(std::memory_order_relaxed) ? -1.0f : 1.0f);
                origin[0] += -nearer * std::sin(yaw) + left * std::cos(yaw);
                origin[2] += -nearer * std::cos(yaw) - left * std::sin(yaw);
                if (heldPair) PlaceUnit(target, origin);
                else mem::SafeWrite(reinterpret_cast<void*>(target + 0x30), origin, sizeof(origin));
                LOG("wesker moves: %s: its side played %.0f cm nearer player 1, %.0f cm to his left", move.name, nearer, left);
            }
            if (move.victim >= kRe6PairVictim) {
                const float yaw = 2.0f * std::atan2(quat[1], quat[3]);
                // Each pair its own place (kRe6PairPlaces; a root's +x is its left: (cos, -sin) in the world).
                float distance = kRe6PairDistance, left = 0.0f;
                for (const Re6PairPlace& place : kRe6PairPlaces)
                    if (std::strcmp(move.id, place.id) == 0) distance = place.distance, left = place.left;
                if (g_pairMirror.load(std::memory_order_relaxed)) left = -left;  // the pair mirrored
                origin[0] += distance * std::sin(yaw) + left * std::cos(yaw);
                origin[2] += distance * std::cos(yaw) - left * std::sin(yaw);
                LOG("wesker moves: %s: its victim placed %.0f cm ahead, %.0f cm to the left%s", move.name, distance, left,
                    g_pairMirror.load() ? " (mirrored: player 1 left-handed)" : "");
                // Its root at frame 0 (the victims re-rooted under their hips: tools/import_re6_melee.py reroot) as the lock will put it, no
                // jump at its first frame.
                float root0[3]{};
                float placed[3] = { origin[0], origin[1], origin[2] };
                if (PairRootAt(victimSlot, 0.0f, root0)) {
                    const float y = facing && !fromBehind ? yaw + 3.14159265f : yaw, c = std::cos(y), s = std::sin(y);
                    placed[0] += root0[0] * c + root0[2] * s;
                    placed[2] += -root0[0] * s + root0[2] * c;
                }
                if (env) {  // it stays where it stands, slid to its place by the lock
                    g_pairLock.slideV[0] = envEnemy[0] - placed[0];
                    g_pairLock.slideV[1] = envEnemy[2] - placed[2];
                    placed[0] = envEnemy[0];
                    placed[2] = envEnemy[2];
                    // From below its side is made 100 cm up from the pair's floor (its unit on player 1's floor, the ledge's height - 100
                    // over it); from above on its own floor.
                    if (const EnvPairGeometry* g = EnvGeometryOf(k); g && g->kind == kEnvBelow) placed[1] = pos[1] + g_envPlan.height - 100.0f;
                    else if (g && g->kind == kEnvAbove) placed[1] = envEnemy[1];
                    mem::SafeWrite(reinterpret_cast<void*>(target + 0x30), envEnemy, sizeof(envEnemy));  // its collision's from there
                    PlaceUnit(target, placed);
                }
                mem::SafeWrite(reinterpret_cast<void*>(target + 0x30), placed, sizeof(placed));
            } else if (env && Re9WallOf(move.id)) {
                // RE9's wall executions (RE4 pairs: the victim's unit at player 1's place, its body moved by the pair's offset in its
                // bones): its unit put so that its body starts where the Majini stands, slid to his place by the lock (slideV).
                const Re9WallPair* r = Re9WallOf(move.id);
                const float yaw = 2.0f * std::atan2(quat[1], quat[3]), c = std::cos(yaw), sn = std::sin(yaw);
                const float left = g_pairMirror.load(std::memory_order_relaxed) ? -r->left : r->left;
                float root0[3]{};
                PairRootAt(victimSlot, 0.0f, root0);
                const float body[2] = { left * c + r->ahead * sn, -left * sn + r->ahead * c };
                const float travel0[2] = { root0[0] * c + root0[2] * sn, -root0[0] * sn + root0[2] * c };
                const float placed[3] = { envEnemy[0] - body[0], pos[1], envEnemy[2] - body[1] };
                g_pairLock.slideV[0] = placed[0] - pos[0] - travel0[0];  // the lock's place at frame 0: his place + the travel + this
                g_pairLock.slideV[1] = placed[2] - pos[2] - travel0[1];
                mem::SafeWrite(reinterpret_cast<void*>(target + 0x30), envEnemy, sizeof(envEnemy));  // its collision's from there
                PlaceUnit(target, placed);
                mem::SafeWrite(reinterpret_cast<void*>(target + 0x30), placed, sizeof(placed));
                LOG("wesker moves: %s: its unit %.0f cm from player 1's place (its body %.0f cm left, %.0f ahead of him)", move.name,
                    std::hypot(g_pairLock.slideV[0], g_pairLock.slideV[1]), left, r->ahead);
            }
            mem::SafeWrite(reinterpret_cast<void*>(target + 0x40), facing ? victimQuat : quat, sizeof(quat));
            if (heldPair) mem::Write(target + 0x1024, facing ? facingYaw : 2.0f * std::atan2(quat[1], quat[3]));  // its world yaw too
            g_thrownMotion = victim;
            g_pairMotion = victim;
            g_pairMotionVictim = victimSlot;
            g_pairMotionAlt = 0;  // a new pair: no other side yet (SetPairLockVictim)
            g_re9PinnedLoop = 0;
            g_thrownLethal = false;
            const DWORD now = GetTickCount();
            g_thrownSince = now ? now : 1;
            g_thrownUnit.store(target, std::memory_order_release);
            g_pairVictimTick = now ? now : 1;
            g_pairVictim = target;
            g_standingPair = StandingEndPair(victimSlot) && (pairMajini || pairPuppet) ? target : 0;
            if (pairMajini) {
                paired = RequestEnemy(target, 0x9C);
            } else {
                if (pairPuppet->ownGetup) {
                    kPuppetMotions[2] = pairPuppet->ownGetup;
                } else {
                    if (!g_majiniRiseList) g_majiniRiseList = LoadList("uEm10", "pawn\\em\\em10\\motion\\em10_g05");
                    const bool rise = g_majiniRiseList && SetBank(target, g_majiniRiseList, kMajiniRiseBank);
                    kPuppetMotions[2] = rise ? (static_cast<uint32_t>(kMajiniRiseBank) << 8) | 0x54 : victim;
                }
                kPuppetMotions[0] = kPuppetMotions[1] = victim;  // its corpse goes on with it (PairCorpseMotion)
                g_pairPuppet = true;
                g_puppetClass = pairPuppet;
                g_puppetThen = -1;
                g_puppetPhase = 1;
                g_puppetMotion = victim;
                g_puppetSince = now ? now : 1;
                g_puppet = target;
                g_puppetOwn = true;
                paired = RequestEnemy(target, pairPuppet->dmg[0]);
                // The licker in its own release (MountMiss): its blow-off if its flinch is refused.
                if (!paired && (pairPuppet == &kLickerPuppet || pairPuppet == &g_dogPuppet)) paired = RequestEnemy(target, pairPuppet->dmg[1]);
                g_puppetOwn = false;
                if (pairPuppet == &kLickerPuppet || pairPuppet == &g_dogPuppet)
                    LOG("wesker moves: the %s %08X plays the dog's side (its motion %X, its Dmg %X / %X): %s", pairPuppet->name,
                        static_cast<unsigned>(target), victim, pairPuppet->dmg[0], pairPuppet->dmg[1], paired ? "its Dmg asked" : "its Dmg refused");
                if (!paired) {
                    g_puppetMotion = 0;
                    EndPuppet(target, "refused its Dmg");
                }
            }
            // Test sliders (user, 2026-10-31: "to move Chris and set it perfectly", removed afterwards): Chris moved
            // from the pair's placement, in his own frame, and turned.
            const int test = move.victim == 2 ? 0 : 1;
            float side = 0.0f, forward = 0.0f, turn = 0.0f;
            if (!facing) PairTestOffset(test, side, forward, turn);  // the RE4 pairs' only
            // Leon's front escape (re4_pairs_shared_origin.lmt 6; user, 2026-11-12: "Chris too far right of the Majini: 15 cm to the left,
            // and turned some ten degrees too far right"): his side + is his left (+x of his frame), his turn + towards his left.
            if (!facing && move.victim == 6) {
                side += 15.0f;
                turn += 10.0f;
            }
            if (side != 0.0f || forward != 0.0f || turn != 0.0f) {
                const float yaw = 2.0f * std::atan2(quat[1], quat[3]);
                const float moved[3] = { pos[0] + forward * std::sin(yaw) + side * std::cos(yaw), pos[1],
                                         pos[2] + forward * std::cos(yaw) - side * std::sin(yaw) };
                const float turned = yaw + turn * 3.14159265f / 180.0f;
                const float q[4] = { 0.0f, std::sin(turned * 0.5f), 0.0f, std::cos(turned * 0.5f) };
                // His yaws too (+0x1024 / +0x2A10, as PlaceAt): with the quaternion alone the game put him back at the blow and the victim
                // locked to him turned with him (user, 2026-11-12: "Chris and the Majini turn right at the moment of the blow").
                PlaceAt(p, moved, q, true);
            }
            if (paired) {
                const float yaw = 2.0f * std::atan2(quat[1], quat[3]);
                const float slideV[2] = { env ? g_pairLock.slideV[0] : 0.0f, env ? g_pairLock.slideV[1] : 0.0f };
                StartPairLock(target, p, move, origin, facing ? facingYaw : yaw, yaw + turn * 3.14159265f / 180.0f);
                // A dog: its own side's root (the licker's slot was read: move.victim) and its half turn on the unit (slot 26 in the game's
                // release convention, tools/re4r_dog_pair.py).
                if (victimSlot != move.victim) g_pairLock.victimIndex = static_cast<uint16_t>(victimSlot);
                if (victimSlot == kDogDogSide) g_pairLock.victimYaw += 3.14159265f;
                // RE9's gun finishers and RE4 Remake's knife decapitations (user, 2026-11-19: "I can be pushed by the other Majini during the
                // executions"; their Leon sides never turn their root): player 1 held on the pair's place and way.
                if (GunFinisherShotFrame(move.id) >= 0.0f || Re4rDecapMove(move.id)) {
                    g_pairLock.held = true;
                    g_pairLock.heldYaw = YawOf(p);
                    // The Majini on its own floor (user, 2026-11-17: "with the shotgun's, by the ground the Majini can be too high or too low" -
                    // its side was put on player 1's floor, 1.85 m away on a slope or steps): its height off his at the start kept.
                    float its[3]{}, mine[3]{};
                    if (mem::SafeRead(reinterpret_cast<void*>(target + 0x30), its, sizeof(its)) &&
                        mem::SafeRead(reinterpret_cast<void*>(p + 0x30), mine, sizeof(mine)))
                        g_pairLock.victimDy = std::clamp(its[1] - mine[1], -80.0f, 80.0f);
                    LOG("wesker moves: %s: player 1 held on the pair (yaw %.0f deg), the Majini %.0f cm off his floor", move.name,
                        g_pairLock.heldYaw * 180.0f / 3.14159265f, g_pairLock.victimDy);
                }
                if (env) {
                    g_pairLock.env = true;
                    if (const EnvPairGeometry* g = EnvGeometryOf(k); g && g->kind == kEnvBelow) {
                        g_pairLock.victimDy = g_envPlan.height - 100.0f;
                        g_pairLock.decayFrom = g->decayFrom;
                        g_pairLock.decayTo = g->decayTo;
                    } else if (g && g->kind == kEnvBarrierDrop) {
                        g_pairLock.fallsOff = true;
                        g_pairLock.edgeN[0] = g_envPlan.edgeN[0];
                        g_pairLock.edgeN[1] = g_envPlan.edgeN[1];
                        g_pairLock.edgeD = g_envPlan.edgeD;
                    } else if (Re9WallOf(move.id)) {
                        g_pairLock.re9Wall = true;
                        g_pairLock.edgeN[0] = g_envPlan.edgeN[0];
                        g_pairLock.edgeN[1] = g_envPlan.edgeN[1];
                        g_pairLock.edgeD = g_envPlan.edgeD;
                        g_re9WallPlane[0] = g_envPlan.edgeN[0];
                        g_re9WallPlane[1] = g_envPlan.edgeN[1];
                        g_re9WallPlane[2] = g_envPlan.edgeD;
                        g_re9WallUnit = target;
                    } else if (g && g->kind == kEnvAbove) {
                        float root0[3]{};
                        g_pairLock.victimDy = -g_envPlan.height;
                        g_pairLock.drivePlayer = true;
                        g_pairLock.dropScale = g_envPlan.height / 100.0f;
                        if (PlayerSideRootAt(move.bank, move.index, 0.0f, root0)) g_pairLock.rootY0 = root0[1];
                    }
                    g_pairLock.slideP[0] = g_pairLock.appliedP[0] = envFrom[0] - pos[0];
                    g_pairLock.slideP[1] = g_pairLock.appliedP[1] = envFrom[2] - pos[2];
                    g_pairLock.slideV[0] = slideV[0];
                    g_pairLock.slideV[1] = slideV[1];
                    g_pairLock.slideFrames = std::clamp(std::max(std::hypot(g_pairLock.slideP[0], g_pairLock.slideP[1]), std::hypot(slideV[0], slideV[1])) /
                                                            6.0f,
                                                        kEnvSlideFrames, 30.0f);
                    LOG("wesker moves: %s: player 1 slid %.0f cm to his place, the Majini %.0f cm to its own", move.name,
                        std::hypot(g_pairLock.slideP[0], g_pairLock.slideP[1]), std::hypot(slideV[0], slideV[1]));
                }
            }
            if (env) {  // where he stood (the lock slides him)
                const float back[3] = { envFrom[0], pos[1], envFrom[2] };
                mem::SafeWrite(reinterpret_cast<void*>(p + 0x30), back, sizeof(back));
            }
            LOG("wesker moves: %s with %s %08X (its side %X from (%.1f %.1f %.1f), Chris moved %.0f / %.0f cm, turned %.0f "
                "deg%s)",
                move.name, pairMajini ? "Majini" : pairPuppet->name, static_cast<unsigned>(target), victim, pos[0], pos[1],
                pos[2], side, forward, turn, paired ? "" : ", its action refused");
            if (!paired) {
                g_pairVictim = 0;
                ReleaseThrown(true);
            }
        }
    }
    if (ThrowMove(k) && target) {
        float pos[3]{};
        if (mem::SafeRead(reinterpret_cast<void*>(p + 0x30), pos, sizeof(pos))) {
            const float yaw = std::atan2(at[0] - pos[0], at[2] - pos[2]);
            if (!g_jillDamageList) g_jillDamageList = LoadList("uEm83", "pawn\\em\\em83\\motion\\em83dmg");
            const bool majini = IsMajiniEnemy(target);
            const PuppetClass* const puppetClass = majini ? nullptr : PuppetClassOf(target);
            const bool executioner = puppetClass && EnsureEnemyActionHook();
            // Jill's second throw on a Majini: Chris's side of it (em84evt 0x00 in its bank C); else her thrown em83dmg.
            const bool second = k == kThrow2Catch && majini;
            if (second && !g_jill2EventList) g_jill2EventList = LoadList("uEm84", "pawn\\em\\em84\\motion\\em84evt");
            const bool banked = second ? g_jill2EventList && SetBank(target, g_jill2EventList, kJill2VictimBank)
                                       : g_jillDamageList && SetBank(target, g_jillDamageList, kJillBank);
            g_thrownMotion = second ? kJill2VictimMotion : kJillThrownMotion;
            if (k == kThrow2Catch && IsJillUnit(target)) {
                StartJillVictim(target, pos, yaw);
            } else if ((majini || executioner) && banked) {
                // Jill's thrown motion from his origin, facing him, as in Caught (her motion keeps her body 102 cm
                // behind its origin: em83dmg 0x23 joint 0 at (10, 99, -102)). BackHoldDmg's init (RVA 0x8269A0) puts it
                // there anyway, on its grabber [+0x1BA4] (his vfunc +0x38(-1)). Its body then pushed him 40-80 cm away
                // (cObjAdj contacts; logged 2026-10-22, user: "a distance between the two"): player.cpp's contact hook
                // drops the contacts with the thrown Majini (user: put 1 m away instead it no longer flew over him).
                const float back = yaw + 3.14159265f;
                const float place[3] = { pos[0], pos[1], pos[2] };
                const float quat[4] = { 0.0f, std::sin(back * 0.5f), 0.0f, std::cos(back * 0.5f) };
                const uintptr_t previous = g_thrownUnit.load(std::memory_order_relaxed);
                if (previous && previous != target) {
                    bool alive = false;
                    for (uintptr_t u : actors::Enemies()) alive = alive || u == previous;
                    ReleaseThrown(alive);
                }
                CollisionOff(target);
                if (previous != target && !mem::Read(target + actors::off::Speed, g_thrownSpeed)) g_thrownSpeed = 0.0f;
                LOG("wesker moves: throw from player (%.1f %.1f %.1f) yaw %.2f, %s (%.1f %.1f %.1f) put at (%.1f %.1f %.1f)",
                    pos[0], pos[1], pos[2], yaw, majini ? "Majini" : puppetClass->name, at[0], at[1], at[2], place[0],
                    place[1], place[2]);
                if (!EnsurePlayerContactHook()) LOG("wesker moves: no contact hook, the Majini will push player 1");
                mem::SafeWrite(reinterpret_cast<void*>(target + 0x30), place, sizeof(place));
                mem::SafeWrite(reinterpret_cast<void*>(target + 0x40), quat, sizeof(quat));
                const DWORD now = GetTickCount();
                g_thrownSince = now ? now : 1;
                g_thrownUnit.store(target, std::memory_order_release);
                if (majini) {
                    if (!RequestEnemy(target, 0x9C)) LOG("wesker moves: Majini refused BackHoldDmg");
                } else {
                    kPuppetMotions[0] = kJillThrownMotion;  // Jill's own (an RE4 pair put its side there)
                    kPuppetMotions[1] = 0xE25;
                    g_pairPuppet = false;
                    if (puppetClass->ownGetup) {
                        kPuppetMotions[2] = puppetClass->ownGetup;
                    } else {
                        if (!g_majiniRiseList) g_majiniRiseList = LoadList("uEm10", "pawn\\em\\em10\\motion\\em10_g05");
                        const bool rise = g_majiniRiseList && SetBank(target, g_majiniRiseList, kMajiniRiseBank);
                        kPuppetMotions[2] = rise ? (static_cast<uint32_t>(kMajiniRiseBank) << 8) | 0x54 : 0xE06;
                        if (!rise) LOG("wesker moves: no Majini getup for the %s, Jill's instead", puppetClass->name);
                    }
                    g_puppetClass = puppetClass;
                    g_puppetThen = -1;
                    g_puppetPhase = 1;
                    g_puppetMotion = kPuppetMotions[0];
                    g_puppetSince = now ? now : 1;
                    g_puppet = target;
                    g_puppetOwn = true;
                    const bool accepted = RequestEnemy(target, puppetClass->dmg[0]);
                    g_puppetOwn = false;
                    if (!accepted) {
                        g_puppetMotion = 0;
                        EndPuppet(target, "refused its Dmg");
                    }
                }
            } else {
                // Another enemy: 70 cm in front of player 1, its back to him, its damage only (user, 2026-10-25: held
                // and killed at the end it one-shot the dogs and the Nightmare DLC's enemies; forced_death.cpp leaves
                // it alone).
                g_throwOther = target;
                const DWORD tick = GetTickCount();
                g_throwOtherTick = tick ? tick : 1;
                const float place[3] = { pos[0] + 70.0f * std::sin(yaw), at[1], pos[2] + 70.0f * std::cos(yaw) };
                mem::SafeWrite(reinterpret_cast<void*>(target + 0x30), place, sizeof(place));
                const float quat[4] = { 0.0f, std::sin(yaw * 0.5f), 0.0f, std::cos(yaw * 0.5f) };
                mem::SafeWrite(reinterpret_cast<void*>(target + 0x40), quat, sizeof(quat));
            }
        }
    }
    if (k == kThrow2Move) g_leapTarget = target;
    if (k == kLedgeKickMove && target) StartLedgeKick(p, target);
    EndStolenWeapon();  // a move started over a stealing one
    g_active = {};
    // A counter given its target (the RE6 parry's riposte): it hits its attacker at its window, contact or not, as the projections.
    g_active.only = ThrowMove(k) || paired || (forced && (Re6CounterMove(k) || k == kRe6Sweep || k == kLedgeKickMove)) ? target : 0;
    g_active.move = &move;
    g_active.tuning = g_startTuningMove == k && g_startTuning ? g_startTuning : move.id;
    g_active.motion = MoveMotion(move.bank, played);  // the pseudo banks resolved
    g_active.start = GetTickCount();
    g_active.yaw = YawOf(p);
    // The table's "Sans invincibilité" boxes (user, 2026-11-12): free or native (a game prompt's swap, MarkNativeTrigger); never a parry's
    // riposte (started within 0.7 s of a parry) nor a counter / parry move.
    {
        const DWORD now = GetTickCount(), parried = g_parryAt.load(), nativeAt = g_nativeTriggerTick.exchange(0);
        const bool riposte = parried && static_cast<int32_t>(now - parried) < 700;
        const bool native = nativeAt && static_cast<int32_t>(now - nativeAt) < 400;
        const bool vulnerable = !riposte && MoveVulnerable(g_active.tuning ? g_active.tuning : move.id, native);
        g_invulnerable = !Re6MeleeVulnerable(k) && !vulnerable;
        if (vulnerable) LOG("wesker moves: %s started %s without its invincibility", move.name, native ? "from a game prompt" : "free");
    }
    if (own || seriesNext || g_spendThisStart) {
        SpendForMove(k);
        NotePaid();
    }
    return true;
}

// player.cpp's cObjAdj contact hook: player 1 is not pushed by the Majini of Jill's throw, nor by the RE6 parry's
// target during the counter.
// action_log.cpp, the units' request hook: "Désaisie façon RE4 (Leon)" notes a Majini's push-off (g_re4FrontEscape above).
bool Player1Dying();  // dying.cpp
bool Re4FrontEscapeRefuses(uintptr_t enemy, int action) {
    // "Désaisie de dos façon RE4 Remake": a Majini's fall out of its back hold noted (TickCombat asks Leon's back escape over it).
    if (action == 0x9C && enemy && g_re4rBackEscape.load(std::memory_order_relaxed) > 0 && !KnifeGrabEscapeRecent()) {
        const uintptr_t p = actors::InGame() ? actors::Player(0) : 0;
        uint32_t its = 0, theirs = 0;
        if (p && !Player1Dying() && mem::Read(p + 0x10E0, theirs) && theirs == 0x80000000 && mem::Read(enemy + 0x10E0, its) && its == 0x9B &&
            IsMajiniEnemy(enemy) && enemy != g_thrownUnit.load(std::memory_order_relaxed)) {
            const DWORD now = GetTickCount();
            g_backEscapeTick = now ? now : 1;
            g_backEscape = enemy;
            LOG("back escape: Majini %08X falls out of its back hold: Leon's RE4 Remake escape asked over it", static_cast<unsigned>(enemy));
        }
        return false;
    }
    if (action != 0x9A || !enemy || !g_re4FrontEscape.load(std::memory_order_relaxed)) return false;
    if (g_letFrontEscape.exchange(false)) return false;  // the fallback's own
    if (KnifeGrabEscapeRecent()) return false;  // "Désaisie au couteau": Leon's knife escape instead
    const uintptr_t p = actors::InGame() ? actors::Player(0) : 0;
    uint32_t its = 0, theirs = 0;
    if (!p || Player1Dying() || !mem::Read(p + 0x10E0, theirs) || theirs != 0x80000000 || !mem::Read(enemy + 0x10E0, its) || its != 0x99 ||
        !IsMajiniEnemy(enemy) || enemy == g_thrownUnit.load(std::memory_order_relaxed))
        return false;
    const DWORD now = GetTickCount();
    g_frontEscapeTick = now ? now : 1;
    g_frontEscape = enemy;
    LOG("front escape: Majini %08X pushed off: Leon's escape asked over it", static_cast<unsigned>(enemy));
    return false;  // its push-off goes on: the pair over it (TickCombat)
}

bool Re4FrontEscapeOn() { return g_re4FrontEscape.load(std::memory_order_relaxed); }  // combo.cpp: no follow-up then
bool Re4rBackEscapeOn() { return g_re4rBackEscape.load(std::memory_order_relaxed) > 0; }  // melee_tuning.cpp: no escape throw then

const char* EnemyActionName(uintptr_t unit, uint32_t action);  // licker.cpp: an action's class name
// parry.cpp: a knife parry on a Majini's plaga eating (its AtkPlagaEat / EatStart / EatBackStart): Leon's grab parry B, the Majini held.
bool StartPlagaEatParry(uintptr_t attacker) {
    constexpr int k = CombatIndex(kPlagaParryMove);
    static_assert(k >= 0);
    uint32_t action = 0;
    if (!attacker || !mem::Read(attacker + 0x10E0, action) || !std::strstr(EnemyActionName(attacker, action), "AtkPlagaEat")) return false;
    // Its jaws open and no bite: both units back to EatStart's widest frame and held (first, before his move: its bite is EatStart's end).
    g_plagaParryUnit = attacker;
    g_plagaParryTick = GetTickCount() | 1;
    const uintptr_t jaw = PlagaJawUnit(attacker);
    g_plagaHeldUnit = attacker;  // its motions remapped to the bite's from its EatStart asked again below
    g_plagaHeldJaw = jaw;
    float speed = 1.0f, jawSpeed = 1.0f;
    if (!mem::Read(attacker + 0xFD4, speed) || speed < 0.05f || speed > 4.0f) speed = 1.0f;
    if (jaw && (!mem::Read(jaw + 0xFD4, jawSpeed) || jawSpeed < 0.05f || jawSpeed > 4.0f)) jawSpeed = 1.0f;
    mem::Write(attacker + 0xFD4, 0.01f);
    if (jaw) mem::Write(jaw + 0xFD4, 0.01f);
    float frame = 0.0f, jawFrame = 0.0f;
    mem::Read(attacker + 0x398, frame);
    if (jaw) mem::Read(jaw + 0x398, jawFrame);
    const bool start = std::strcmp(EnemyActionName(attacker, action), "cEm10ActAtkPlagaEatStart") == 0;
    if (start && jaw) {
        mem::Write(attacker + 0x398, kPlagaOpenFrame);
        mem::Write(jaw + 0x398, kPlagaOpenFrame);
    }
    // Its bite already queued (user, 2026-11-16: still cut once in a few: no request of his, no claim, no hit - the bite connected and
    // asked its AtkPlagaEat before the parry, taken at its next update, whose event drives player 1, 0x80000000): EatStart asked
    // again over it, put back at the open jaws' frame once it restarts (TickPlagaParried).
    bool requeued = false;
    if (start) {
        const int again = PlayerActionNamed(attacker, "cEm10ActAtkPlagaEatStart");
        requeued = again >= 0 && RequestEnemy(attacker, static_cast<uint32_t>(again));
    }
    uint8_t claimed = 0;  // player 1 already claimed by a grab (P+0x18DC bit 0)?
    if (const uintptr_t p1 = actors::Player(0)) mem::Read(p1 + 0x18DC, claimed);
    LOG("wesker moves: the parasite %08X parried at its frame %.1f (its jaw %08X at %.1f; player 1 claimed %d)%s", static_cast<unsigned>(attacker),
        frame, static_cast<unsigned>(jaw), jawFrame, claimed & 1, start && jaw ? (requeued ? ": both back to the open jaws' frame, EatStart asked again" : ": both back to the open jaws' frame") : "");
    EnsureGrabRefusalHook();
    if (!StartCombatMove(k, attacker, true)) {
        mem::Write(attacker + 0xFD4, speed);
        if (jaw) mem::Write(jaw + 0xFD4, jawSpeed);
        return false;
    }
    // Put 20 cm to his right (user, 2026-11-16: "Chris is much too far to the right of the parasite: side by side, the knife in the void";
    // forward (sin yaw, cos yaw), +x his left at yaw 0), then 30 cm from him along that line (user: 97 cm then 77 "still too far": "bring it
    // to 30 cm between the two").
    if (const uintptr_t p1 = actors::Player(0)) {
        // A's hand nearly straight ahead: 10 cm (B's 20; user: "Chris is slightly to the right")
        // 30 cm, then 45 and 60 asked while its root travel still moved it after the placing (60: "too far now"); 45 held in place
        // 50 since EatStart's frame 65 (user: "it leans more, it looks closer: 5 cm back"), then 55 ("5 cm further again").
        constexpr float kPlagaParryRight = 10.0f, kPlagaParryApart = 55.0f;
        float at[3]{}, me[3]{};
        if (mem::SafeRead(reinterpret_cast<void*>(attacker + 0x30), at, sizeof(at)) &&
            mem::SafeRead(reinterpret_cast<void*>(p1 + 0x30), me, sizeof(me))) {
            const float yaw = YawOf(p1);
            at[0] -= std::cos(yaw) * kPlagaParryRight;
            at[2] += std::sin(yaw) * kPlagaParryRight;
            float dx = at[0] - me[0], dz = at[2] - me[2];
            const float d = std::hypot(dx, dz);
            if (d > 1.0f) {
                dx /= d;
                dz /= d;
            } else {
                dx = std::sin(yaw);
                dz = std::cos(yaw);
            }
            at[0] = me[0] + dx * kPlagaParryApart;
            at[2] = me[2] + dz * kPlagaParryApart;
            mem::SafeWrite(reinterpret_cast<void*>(attacker + 0x30), at, sizeof(at));
        }
    }
    EnsurePlayerContactHook();  // no push between them while it is held
    const DWORD now = GetTickCount();
    g_plagaParried = { attacker, speed, now ? now : 1, false, jaw, jawSpeed };
    g_plagaParried.placed = mem::SafeRead(reinterpret_cast<void*>(attacker + 0x30), g_plagaParried.place, sizeof(g_plagaParried.place));
    g_plagaHeldUnit = attacker;
    if (const uintptr_t p1 = actors::Player(0)) {
        float a[3]{}, b[3]{};
        if (mem::SafeRead(reinterpret_cast<void*>(attacker + 0x30), a, sizeof(a)) && mem::SafeRead(reinterpret_cast<void*>(p1 + 0x30), b, sizeof(b)))
            LOG("wesker moves: the parried parasite %08X put %.0f cm from player 1", static_cast<unsigned>(attacker), std::hypot(a[0] - b[0], a[2] - b[2]));
    }
    LOG("wesker moves: the parasite %08X's %s parried: Leon's grab parry A, it is held until frame %.0f", static_cast<unsigned>(attacker),
        EnemyActionName(attacker, action), kPlagaPull);
    return true;
}

// licker.cpp's "Désaisie au couteau": the game let player 1 go (or will at once); Leon's knife escape over his release (TickKnifeEscapeMove).
void RequestKnifeGrabEscape(uintptr_t holder) {
    const DWORD now = GetTickCount();
    g_knifeEscapeHolder = holder;
    g_knifeEscapeTick = now ? now : 1;
    g_knifeEscapeFailed = false;
    g_knifeEscapePending = true;
}

// player.cpp's contact hook: a Majini is breaking player 1's neck (user, 2026-11-12: "cut Chris's collisions while he is executed by a
// neck break: the enemies around push him and he is out of line during the execution").
bool Player1NeckBroken() { return g_neckKiller.load(std::memory_order_relaxed) != 0; }

// licker.cpp: the Majini `majini` holding player 1 from behind breaks his neck (TickNeckBreak above).
bool StartReversedNeckBreak(uintptr_t majini) {
    const uintptr_t p = actors::InGame() ? actors::Player(0) : 0;
    uintptr_t list = 0;
    float pos[3]{}, quat[4]{};
    if (!p || !majini || g_neckKiller.load() || !mem::Read(p + 0xA88 + 4 * 1, list) || !list ||
        !mem::SafeRead(reinterpret_cast<void*>(majini + 0x30), pos, sizeof(pos)) ||
        !mem::SafeRead(reinterpret_cast<void*>(majini + 0x40), quat, sizeof(quat)) || !EnsureSetMotionHook())
        return false;
    // Always Chris's neck break (user, 2026-10-31: with Sheva "it played the throat cut" - her Leg Back NECK is her knife
    // across the throat): his own list for Chris (melee rows 0 / 8), else Chris's in the player's bank 1.
    const int row = Player1MeleeRow();
    const bool own = row == 0 || row == 8;
    const char* name = "not Chris's";
    g_neckAttacker = kNeckAttacker;
    g_neckVictim = kNeckVictim;
    if (!own) {
        void* chris = LoadList("uPl00ChrisNormal", "pawn\\pl\\pl00\\motion\\pl00action");
        if (!chris) {
            LOG("back grab: player 1's melee row %d (%s), no Chris's list", row, name);
            return false;
        }
        if (!g_neckOwnList || g_neckListPlayer != p) {
            g_neckOwnList = reinterpret_cast<void*>(list);
            g_neckListPlayer = p;
        }
        g_neckRestoreAt = 0;
        if (reinterpret_cast<uintptr_t>(chris) != list && !SetBank(p, chris, 1)) return false;
        list = reinterpret_cast<uintptr_t>(chris);
        LOG("back grab: player 1's melee row %d (%s): Chris's neck break lent", row, name);
    }
    if (!SetBank(majini, reinterpret_cast<void*>(list), kNeckBank)) return false;
    const uintptr_t previous = g_thrownUnit.load(std::memory_order_relaxed);
    if (previous && previous != majini) {
        bool alive = false;
        for (uintptr_t u : actors::Enemies()) alive = alive || u == previous;
        ReleaseThrown(alive);
    }
    CollisionOff(majini);
    if (previous != majini && !mem::Read(majini + actors::off::Speed, g_thrownSpeed)) g_thrownSpeed = 0.0f;
    if (!EnsurePlayerContactHook()) LOG("back grab: no contact hook, the Majini will push player 1");
    const DWORD now = GetTickCount();
    std::memcpy(g_neckOrigin, pos, sizeof(pos));
    std::memcpy(g_neckQuat, quat, sizeof(quat));
    g_neckSince = now;
    g_neckPlayed = false;
    g_neckLength = 281.0f;
    g_thrownMotion = (static_cast<uint32_t>(kNeckBank) << 8) | g_neckAttacker;
    g_thrownLethal = false;
    g_thrownSince = now ? now : 1;
    g_thrownUnit.store(majini, std::memory_order_release);
    g_neckKiller = majini;
    g_neckMajini = majini;
    g_neckMajiniSince = now ? now : 1;
    if (!EnsureEnemyActionHook()) LOG("back grab: no enemy request hook, the Majini will end lying");
    const bool killer = RequestEnemy(majini, 0x9C);
    const bool victim = PlayWeskerMove(1, g_neckVictim);
    float before = 0;
    mem::Read(p + 0x1024, before);
    PlaceAt(p, pos, quat, true);
    LOG("back grab: Majini %08X breaks player 1's neck (its 0x%X %s, his 0x%X %s) from (%.0f %.0f %.0f), yaw %.2f (his "
        "%.2f)",
        static_cast<unsigned>(majini), g_thrownMotion.load(), killer ? "asked" : "refused", (1u << 8) | g_neckVictim,
        victim ? "asked" : "refused", pos[0], pos[1], pos[2], 2.0f * std::atan2(quat[1], quat[3]), before);
    if (!victim) NeckBreakKill(p, "his victim's motion refused");
    return true;
}

// parry.cpp / perfect_dodge.cpp: player 1 having his neck broken by a Majini from behind - no parry nor dodge then (user,
// 2026-10-31: an RE6 parry's counter replaced his victim's motion and he died at once).
bool Player1InNeckBreak() { return g_neckKiller.load(std::memory_order_relaxed) != 0; }

uintptr_t WeskerThrownUnit() {
    const uintptr_t thrown = g_thrownUnit.load(std::memory_order_relaxed);
    if (thrown) return thrown;
    if (const uintptr_t jill = g_jillVictim.load(std::memory_order_relaxed)) return jill;
    return g_counterTarget.load(std::memory_order_relaxed);
}

// parry.cpp: the one enemy Jill's throw throws (a big Majini blown off by nothing else).
uintptr_t JillThrownUnit() { return g_thrownUnit.load(std::memory_order_relaxed); }

// forced_death.cpp: Wesker left lying in a player's synchronised kill (the victim's event, no death of his): his getup
// from the belly through the driven puppet (DmgS 0x59 carrying em80 0x0E), then his AI (the final one: on his knees).
bool WeskerForcedGetup(uintptr_t wesker) {
    const PuppetClass* const puppetClass = PuppetClassOf(wesker);
    if (!puppetClass || !puppetClass->driven || g_puppet.load() || !EnsureEnemyActionHook()) return false;
    kPuppetMotions[2] = puppetClass->fallenGetup ? puppetClass->fallenGetup : puppetClass->ownGetup;
    g_puppetThen = puppetClass->afterFallen;
    g_puppetClass = puppetClass;
    const DWORD now = GetTickCount();
    g_puppetSince = now ? now : 1;
    g_puppetMotion = kPuppetMotions[2];
    g_puppetPhase = 3;
    g_puppet = wesker;
    g_puppetOwn = true;
    const bool accepted = RequestEnemy(wesker, puppetClass->dmg[1]);
    g_puppetOwn = false;
    if (!accepted) {
        g_puppetMotion = 0;
        g_puppet = 0;
        g_puppetPhase = 0;
        g_puppetThen = -1;
    }
    LOG("wesker moves: %s %08X forced getup %X (Dmg %X %s)", puppetClass->name, static_cast<unsigned>(wesker),
        kPuppetMotions[2], puppetClass->dmg[1], accepted ? "accepted" : "refused");
    return accepted;
}

// parry.cpp, "Riposte de la parade": an enemy Jill's throw can take (a standing Majini, its parasite in or out, an
// Executioner, a chainsaw Majini, Jill), and the throw on it at the next frame.
bool WeskerCanThrow(uintptr_t enemy) {
    int16_t health = 0;
    if (!enemy || !mem::Read(enemy + 0x1364, health) || health <= 0 || CannotBeThrown(enemy) || IsParasiteOut(enemy))
        return false;
    return IsMajiniEnemy(enemy) || PuppetClassOf(enemy) || IsJillUnit(enemy);
}

// "Ground de RE6 avec une arme à deux mains ou le couteau" (user, 2026-11-09: "an option that replaces everyone's Ground when they hold a
// two-handed weapon", "the same rule for the knife"): action_log.cpp's player request hook, player 1's Ground 0x38 on his melee target
// (+0x2DA4) becomes RE6's with a two-handed weapon (n° 13) or the knife (n° 14) in hand; refused there, played the next frame.
std::atomic<bool> g_re6GroundWeapons{ false };
uint16_t PlayerHeldItem(uintptr_t player);  // knife.cpp
bool IsKnifeItem(uint16_t id);              // inventory.cpp
void RequestCombatMove(int k, uintptr_t target);  // below

// The throat cut in place of a Leg Back with the knife in hand, whatever option (user, 2026-11-10: "the throat cut replaces the
// character's Leg Back if he has the knife in hand"; then "it did not work" - his Leg Back slot was swapped to Chris's RE6 one, and the
// rule sat under the RE6 Ground's option, off): the game's Leg Back here and a swapped Leg Back slot (swaps.cpp MeleeSwapThrow).
int KnifeLegBackMove(uintptr_t p) {
    const uint16_t held = p ? PlayerHeldItem(p) : 0;
    if (!IsKnifeItem(held)) return -1;
    if (IsRe9Axe(held) && PairSlotLoaded(160)) return CombatIndex("melee.free_re9_axe_leg_back");  // RE9's axe: its head-grab sneak kill
    return CombatIndex("melee.free_re6_common_throat_cut");
}

// RE6's Ground by the weapon in hand (the option on): two-handed n° 13, the knife n° 14, else -1. Also for a swapped Ground slot (user,
// 2026-11-10: "the knife Ground does not work either: I equipped a knife and it played Jake's Ground" - his Ground slot swapped).
// The knife's whatever option, as the knife counter and the throat cut (user, 2026-11-10: "the three must work like that: the knife
// counter, the knife Ground and the knife Leg Back"); the two-handed weapon's under the option.
int WeaponGroundMove(uintptr_t p) {
    if (!p) return -1;
    if (IsKnifeItem(PlayerHeldItem(p))) return kRe6GroundKnifeMove;
    return g_re6GroundWeapons.load(std::memory_order_relaxed) && Re6WeaponTwoHanded(p) ? kRe6GroundLongMove : -1;
}

// RE4 Remake's knife decapitations in place of the Finishers and the Ground with the knife in hand (user, 2026-11-19: "we already replaced
// the Leg Back and the Ground with a knife in hand, now the same with the Finishers front and back"; "the Ground on the belly and on the
// back too, to replace RE6's: I prefer RE4's"): on a Majini only (their sides are a Ganado's), both lists holding them (the public
// build's data). A kneeling Majini (its hips under 75 cm above its feet: a leg shot's DmgLeg, ForceMajiniState 14..18) gets the kneeling
// variants.
// "Ground : seulement avec un couteau" / "Finishers : seulement avec un couteau" (swaps.cpp; user, 2026-11-19: "an option that disables
// the Grounds without a knife in the current sheath place or in hand, the same for the Finishers: they force RE4's knife finishers in
// place of the native ones"; off, "the behaviour of the RE6 counters, Grounds and Leg Back: the knife finishers with a knife in hand or
// aiming with the sheath's knife"): on, a knife in the sheath's place in use (not broken) counts as one in hand - its move draws it
// (KnifeIntoHand) - and without any knife the press is refused.
std::atomic<bool> g_groundKnifeOnly{ false }, g_finisherKnifeOnly{ false };
bool KnifeSlotHoldsKnife(int playerIndex);  // inventory.cpp: a knife in the sheath's place in use (not "Rien")
bool SheathKnifeBroken(int playerIndex);    // knife_icon.cpp: "Durabilité du couteau"
bool Re4rDecapMove(const char* id) {
    return std::strncmp(id, "melee.free_leon_r_decap_", 24) == 0 || std::strncmp(id, "melee.free_re9_axe_fin_", 23) == 0 ||
           std::strncmp(id, "melee.free_re9_axe_ground", 25) == 0 || std::strcmp(id, "melee.free_re9_axe_leg_back") == 0;  // RE9's axe's too
}
bool AxeGroundId(const char* id) { return std::strncmp(id, "melee.free_re9_axe_ground", 25) == 0; }
// RE9's axe escape B (the axe blow that knocks it down, dead: no head blown) only when it kills: its row's damage (x the table's multiplier, "Tue d'un coup")
// against the holder's health.
bool AxeEscapeKills(uintptr_t holder) {
    const int k = CombatIndex("melee.free_re9_axe_escape_b");
    int16_t health = 0;
    if (k < 0 || !holder || !mem::Read(holder + 0x1364, health) || health <= 0) return false;
    MoveTuning tuning;
    int damage = kCombat[k].damage;
    if (GetMoveTuning(kCombat[k].id, tuning) && !tuning.HitsDefault()) {
        if (tuning.kill) return true;
        damage = static_cast<int>(static_cast<float>(damage) * tuning.damage + 0.5f);
    }
    return damage >= health;
}
bool AxeTwoStageMove(const char* id) {
    // Not the escape B (user, 2026-11-19: "no head blown on the escape: only on the Grounds, the finishers and the Leg Back").
    return std::strncmp(id, "melee.free_re9_axe_fin_", 23) == 0 || AxeGroundId(id) || std::strcmp(id, "melee.free_re9_axe_leg_back") == 0;
}
// RE9's axe moves out of the free melee table, their group's row instead: the finishers' variants ("_c" / "_l" / "_r"), the escapes' ("_a" /
// "_b"), the Grounds'.
bool AxeVariantId(const char* id) {
    const size_t n = std::strlen(id);
    return ((std::strncmp(id, "melee.free_re9_axe_fin_", 23) == 0 || std::strncmp(id, "melee.free_re9_axe_escape_", 26) == 0) && n > 2 &&
            id[n - 2] == '_') ||
           std::strncmp(id, "melee.free_re9_axe_ground_", 26) == 0;
}
// The weapon the Finisher / Ground would use is one of RE9's axes: the one in hand, else the sheath's (with the option, as KnifeForDecap).
bool IsRe9Axe(uint16_t item) { return NewWeaponAxes() && (item == 0x0118 || item == 0x0128); }
bool DecapWithAxe(uintptr_t p, bool finisher) {
    const uint16_t held = p ? PlayerHeldItem(p) : 0;
    if (IsKnifeItem(held)) return IsRe9Axe(held);
    return (finisher ? g_finisherKnifeOnly : g_groundKnifeOnly).load(std::memory_order_relaxed) && IsRe9Axe(KnifeSlotItem(0));
}
// RE9's axe finisher of a group (front / back, standing / kneeling) by the side player 1 stands on round the Majini: his angle from its
// body's front (+ its left; mirrored for a left-handed player 1) nearest the variant's (measured on the pairs' frame 0).
struct AxeFinisherSide {
    const char* id;
    float angle;
};
constexpr AxeFinisherSide kAxeFinisherSides[4][3] = {
    { { "melee.free_re9_axe_fin_front_c", -16.0f }, { "melee.free_re9_axe_fin_front_l", -59.0f }, { "melee.free_re9_axe_fin_front_r", 15.0f } },
    { { "melee.free_re9_axe_fin_back_c", -175.0f }, { "melee.free_re9_axe_fin_back_l", 167.0f }, { "melee.free_re9_axe_fin_back_r", -130.0f } },
    // Kneeling front F (g1000) and back R (g1007): Leon's body was 70-80 cm under his root and aside in both (user, 2026-11-19: "Chris very
    // far from the enemy, their legs in the ground; repair them"), the offset taken off by tools/re9_axe_pairs.py fix_body_offset.
    { { "melee.free_re9_axe_fin_front_kneel_c", -10.0f }, { "melee.free_re9_axe_fin_front_kneel_l", -31.0f },
      { "melee.free_re9_axe_fin_front_kneel_r", 56.0f } },
    { { "melee.free_re9_axe_fin_back_kneel_c", -169.0f }, { "melee.free_re9_axe_fin_back_kneel_l", 132.0f },
      { "melee.free_re9_axe_fin_back_kneel_r", -129.0f } },
};
int AxeFinisherFor(uintptr_t p, uintptr_t target, bool back, bool kneeling) {
    float body = 0.0f, hips[3]{}, me[3]{};
    uint8_t hand = 0;
    if (!p || !target || !PairSlotLoaded(177) || !BodyYaw(target, body) || !HipsWorld(target, hips) ||
        !mem::SafeRead(reinterpret_cast<void*>(p + 0x30), me, sizeof(me)))
        return -1;
    float angle = (std::atan2(me[0] - hips[0], me[2] - hips[2]) - body) * 180.0f / 3.14159265f;
    while (angle > 180.0f) angle -= 360.0f;
    while (angle < -180.0f) angle += 360.0f;
    if (mem::Read(p + 0x1AF9, hand) && hand == 1) angle = -angle;  // a left-handed player 1: the pair mirrored
    const AxeFinisherSide* sides = kAxeFinisherSides[(back ? 1 : 0) + (kneeling ? 2 : 0)];
    int best = sides[0].id ? 0 : 1;
    float bestGap = 1e9f;
    for (int i = 0; i < 3; ++i) {
        if (!sides[i].id) continue;
        float gap = std::fabs(angle - sides[i].angle);
        if (gap > 180.0f) gap = 360.0f - gap;
        if (gap < bestGap) bestGap = gap, best = i;
    }
    LOG("wesker moves: RE9's axe finisher on %08X: player 1 at %.0f deg of its front -> %s", static_cast<unsigned>(target), angle, sides[best].id);
    return CombatIndex(sides[best].id);
}
bool KnifeForDecap(uintptr_t p, bool finisher) {
    if (!p) return false;
    if (IsKnifeItem(PlayerHeldItem(p))) return true;
    const bool sheathToo = (finisher ? g_finisherKnifeOnly : g_groundKnifeOnly).load(std::memory_order_relaxed);
    return sheathToo && KnifeSlotHoldsKnife(0) && !SheathKnifeBroken(0);
}
bool Re4rDecapReady(uintptr_t p, uintptr_t target, bool finisher) {
    return p && target && KnifeForDecap(p, finisher) && IsMajiniEnemy(target) && PairSlotLoaded(92);
}
// The option on and no knife at all: the Ground / Finisher refused (true).
bool KnifeOnlyRefuses(uintptr_t p, bool finisher) {
    if (!(finisher ? g_finisherKnifeOnly : g_groundKnifeOnly).load(std::memory_order_relaxed) || KnifeForDecap(p, finisher)) return false;
    LOG("wesker moves: %s refused: no knife in hand nor in the sheath (\"%s : seulement avec un couteau\")", finisher ? "Finisher" : "Ground",
        finisher ? "Finishers" : "Ground");
    return true;
}
// action_log.cpp: the Finisher / Ground prompts not offered to player 1 while that press would be refused (user, 2026-11-19: "with the
// option, if the finishers are refused, better not to show the prompt: no impression of a bug").
bool KnifeOnlyHidesPrompt(bool finisher) {
    return (finisher ? g_finisherKnifeOnly : g_groundKnifeOnly).load(std::memory_order_relaxed) && !KnifeForDecap(actors::Player(0), finisher);
}
// "Esquives de Leon : course murale près d'un mur" (user, 2026-11-19: "if the character is near a wall, he plays the wall run when he
// dodges with Leon's dodges"): RE4's laser room wall run (r318:077: he runs at a wall ahead, up it to 3 m, back flips off it and lands
// near his start). The game thread (LeonWallRunTick, quick_knife.cpp's pad queries) sweeps the game's ledge probe 8 ways round player 1
// at 1 m every 100 ms and keeps the nearest wall within reach; a Leon-style dodge then (swaps.cpp PlayStyledDodge) turns him to face it
// and plays the run from his last step (user, 2026-11-19: "only when I am against the wall, a slider for the distance; otherwise Leon's
// other dodges keep their effect").
std::atomic<bool> g_wallRunOn{ false };
std::atomic<DWORD> g_wallSeenTick{ 0 };
std::atomic<float> g_wallNormalX{ 0.0f }, g_wallNormalZ{ 0.0f }, g_wallDistance{ 0.0f };
std::atomic<float> g_wallRunReach{ 70.0f };  // its slider: the wall at most this far (cm) from player 1's place
Feature* g_wallRunFeature = nullptr;          // the option (its slider's value read by LeonWallRunTick)
std::atomic<uint32_t> g_wallBits{ 0 }, g_wallLowBits{ 0 }, g_wallHighBits{ 0 };  // its collision bits (logged: an invisible wall to tell)
void LeonWallRunTick() {
    if (!g_wallRunOn.load(std::memory_order_relaxed)) return;
    if (g_wallRunFeature) g_wallRunReach = g_wallRunFeature->value;
    static DWORD last = 0;
    const DWORD now = GetTickCount();
    if (now - last < 150) return;
    last = now;
    const uintptr_t p = actors::InGame() ? actors::Player(0) : 0;
    float at[3]{};
    if (!p || !mem::SafeRead(reinterpret_cast<void*>(p + 0x30), at, sizeof(at))) return;
    // Real walls only (user, 2026-11-19: "not the barriers nor the invisible walls"): the scenery executions' sorting (FindEnvObstacles: a
    // wall met at 70 / 95 cm and at 150 cm alike, no top within reach, not a drop's edge nor a barrier over one), then a sweep at 250 cm
    // meeting it there too (it is tall: he runs up it to 3 m). No unit to keep clear of: `avoid` far away.
    const float reach = g_wallRunReach.load(std::memory_order_relaxed);
    const float away[3] = { at[0] + 100000.0f, at[1], at[2] };
    EnvObstacle obstacles[16];
    const int count = FindEnvObstacles(at, away, reach + 20.0f, obstacles, 16);
    float best = 1e9f, nx = 0.0f, nz = 0.0f;
    uint32_t bits = 0, low = 0, high = 0;
    for (int i = 0; i < count; ++i) {
        const EnvObstacle& o = obstacles[i];
        if (!o.wall || o.ledge || o.barrier || o.top >= 0.0f || o.dist > reach || o.dist >= best) continue;
        EnvHit hit;
        const float towards = std::atan2(-o.n[0], -o.n[1]);
        if (!EnvProbe(at, towards, 250.0f, o.dist + 60.0f, 10.0f, hit) ||
            std::fabs(std::hypot(hit.point[0] - at[0], hit.point[2] - at[2]) - o.dist) > 35.0f)
            continue;  // not as tall
        best = o.dist;
        nx = o.n[0];
        nz = o.n[1];
        bits = o.bits, low = o.lowBits, high = o.highBits;
    }
    if (best > 1e8f) return;
    g_wallNormalX = nx;
    g_wallNormalZ = nz;
    g_wallDistance = best;
    g_wallBits = bits;
    g_wallLowBits = low;
    g_wallHighBits = high;
    g_wallSeenTick = now ? now : 1;
}
// swaps.cpp: a Leon-style dodge near a wall - player 1 turned to face it, `move` the run for its distance; false: no wall seen just now.
bool LeonWallRunMove(uintptr_t p, const char*& move) {
    if (!g_wallRunOn.load(std::memory_order_relaxed) || !p) return false;
    const DWORD seen = g_wallSeenTick.load(std::memory_order_relaxed);
    if (!seen || GetTickCount() - seen > 300) return false;
    float pos[3]{};
    if (!mem::SafeRead(reinterpret_cast<void*>(p + 0x30), pos, sizeof(pos))) return false;
    const float d = g_wallDistance.load(std::memory_order_relaxed);
    const float point[3] = { pos[0] - g_wallNormalX.load() * 100.0f, pos[1], pos[2] - g_wallNormalZ.load() * 100.0f };
    FacePlayerTowards(p, point);  // the normal points at him: facing it = along minus it
    move = "melee.free_leon_dodge_wall_run_near";
    LOG("wesker moves: Leon's dodge near a wall %.0f cm away: %s (its bits: game %X, low %X, high %X)", d, move, g_wallBits.load(),
        g_wallLowBits.load(), g_wallHighBits.load());
    return true;
}

// action_log.cpp: the press of this Finisher / Ground prompt would play RE4 Remake's knife one (a knife in hand or in the sheath, on a
// Majini: player 1's melee target +0x2DA4) - its prompt then free of stamina out of strict mode; the game's own stay hidden (user,
// 2026-11-19: "the normal Grounds and Finishers still hidden with that option, the knife ones accessible").
bool KnifeDecapAvailable(bool finisher, uintptr_t owner) {
    const uintptr_t p = actors::Player(0);
    // The prompt's owner (button +4: the enemy it is on) - player 1's melee target is not set yet while the prompt is only offered (user,
    // 2026-11-19: the Ground hidden with the knife in the sheath, shown only in the knife aim).
    uint32_t target = static_cast<uint32_t>(owner);
    if (p && (!target || !Re4rDecapReady(p, target, finisher))) {  // not the enemy itself: player 1's melee target
        target = 0;
        mem::Read(p + 0x2DA4, target);
    }
    if (!p || !target || !Re4rDecapReady(p, target, finisher)) return false;
    return finisher || Re4rGroundFor(p, target) >= 0;
}
int KnifeFinisherMove(uintptr_t p, uintptr_t target, bool back) {
    if (!Re4rDecapReady(p, target, true)) return -1;
    // Kneeling (user, 2026-11-19: "why did it play the standing back and front ones when it was kneeling?" - the hips under 75 cm missed it):
    // its leg damage action (DmgLeg 0x70, the leg shot's kneel and the forced kneeling states), else its head under 125 cm above its feet (a
    // kneeling Majini's hips stay at 88 cm, its head at 105: logged 2026-11-19; standing, its head is near 160).
    float hips[3]{}, head[3]{}, at[3]{};
    uint32_t action = 0, motion = 0;
    mem::Read(target + 0x10E0, action);
    mem::Read(target + 0x384, motion);
    const bool placed = HipsWorld(target, hips) && mem::SafeRead(reinterpret_cast<void*>(target + 0x30), at, sizeof(at));
    JointWorldById(target, 4, head);
    const bool kneeling = action == 0x70 || (placed && head[1] - at[1] < 125.0f);
    LOG("wesker moves: knife finisher on %08X (action %X, motion %X): hips %.0f cm, head %.0f cm above its feet -> %s", static_cast<unsigned>(target),
        action, motion & 0xFFFF, placed ? hips[1] - at[1] : -1.0f, placed ? head[1] - at[1] : -1.0f, kneeling ? "kneeling" : "standing");
    if (DecapWithAxe(p, true))  // RE9's axe (user, 2026-11-19): its finishers by the side player 1 stands on
        if (const int axe = AxeFinisherFor(p, target, back, kneeling); axe >= 0) return axe;
    return CombatIndex(back ? (kneeling ? "melee.free_leon_r_decap_back_kneel" : "melee.free_leon_r_decap_back")
                            : (kneeling ? "melee.free_leon_r_decap_front_kneel" : "melee.free_leon_r_decap_front"));
}
// The Ground: RE4 Remake's by its side and player 1's place, else RE6's by the weapon (WeaponGroundMove).
int KnifeGroundMove(uintptr_t p, uintptr_t target) {
    if (Re4rDecapReady(p, target, false))
        if (const int k = Re4rGroundFor(p, target); k >= 0) return k;
    return WeaponGroundMove(p);
}
// The back finishers turn the knife over while the blade goes in (Leon's R_Wep 163-165 degrees from his hold: research/re4r_anims/live
// knife_grip.py), back to his hold at their end.
bool Re4rReverseGripAt(const char* id, float frame) {
    if (std::strcmp(id, "melee.free_leon_r_decap_back") == 0) return frame >= 6.0f && frame < 114.0f;
    if (std::strcmp(id, "melee.free_leon_r_decap_back_kneel") == 0) return frame < 162.0f;
    return false;
}

bool Re6GroundRequest(uintptr_t p, int action) {
    const bool finisher = action == 0x34 || action == 0x35 || action == 0x42;  // Finisher Back / Front (0x42: its other site)
    if ((action != 0x38 && action != 0x39 && !finisher) || !p || p != actors::Player(0)) return false;
    uint32_t target = 0;
    if (!mem::Read(p + 0x2DA4, target) || !target) return false;
    if ((finisher || action == 0x38) && KnifeOnlyRefuses(p, finisher)) return true;
    if (finisher) {
        const int k = KnifeFinisherMove(p, target, action == 0x34);
        if (k < 0) return false;
        LOG("wesker moves: Finisher %X -> %s on %08X", action, kCombat[k].name, static_cast<unsigned>(target));
        RequestCombatMove(k, target);
        return true;
    }
    if (action == 0x39) {
        const int cut = KnifeLegBackMove(p);  // RE6's throat cut, or RE9's axe's sneak kill
        if (cut < 0) return false;
        LOG("wesker moves: Leg Back 0x39 -> %s on %08X", kCombat[cut].name, static_cast<unsigned>(target));
        RequestCombatMove(cut, target);
        return true;
    }
    const int k = KnifeGroundMove(p, target);  // the knife's always (RE4 Remake's on a Majini), the two-handed weapon's under the option
    if (k < 0) return false;
    LOG("wesker moves: Ground 0x38 -> %s on %08X", kCombat[k].name, static_cast<unsigned>(target));
    RequestCombatMove(k, target);
    return true;
}

// combo.cpp (front escape follow-up) and swaps.cpp (melee swaps): free melee move `k` (kCombat order: 0-2 Wesker's kicks,
// 3 his sweep, 4 his kick series, 5 Jill's throw, 6-11 his dodges) on a target, the next frame.
void RequestCombatMove(int k, uintptr_t target) {
    if (k < 0 || k >= static_cast<int>(std::size(kCombat))) return;
    const DWORD now = GetTickCount();
    g_moveRequestTick = now ? now : 1;
    g_moveRequestTarget = target;
    g_moveRequestChained = false;
    g_moveRequestSpend = false;
    g_moveRequest = k;
}

// parry.cpp, "Projection de Josh": his counter on the parry's attacker at the next render frame (as the throw's
// riposte); false when his list cannot be loaded (the knife slash then).
bool PlayJoshCounter(uintptr_t target) {
    if (!target || !JoshActionList()) return false;
    RequestCombatMove(kJoshCounterMove, target);
    LOG("wesker moves: Josh's counter asked on %08X", static_cast<unsigned>(target));
    return true;
}

void RequestThrowRiposte(uintptr_t enemy) {
    const DWORD now = GetTickCount();
    g_throwRiposteTick = now ? now : 1;
    g_throwRiposte = enemy;
}

// melee_tuning.cpp's "Projection en se libérant d'une saisie de dos": thrown once player 1 is out of the hold's event (TickCombat).
void RequestEscapeThrow(uintptr_t enemy) {
    const DWORD now = GetTickCount();
    g_escapeThrowTick = now ? now : 1;
    g_escapeThrow = enemy;
}

// swaps.cpp, a melee slot swapped to Jill's throw: its prompt's enemy (a Majini kneeling on a Leg prompt too), or the
// nearest one.
void RequestThrowFromMelee(uintptr_t target) {
    const DWORD tick = GetTickCount();
    g_nativeTriggerTick = tick ? tick : 1;  // a melee swap's throw: its prompt's
    // "Utiliser les back-up" (melee_tuning.cpp): a melee swap's throw on an enemy that refuses it plays its back-up.
    if (const std::string backup = BackupFor(kCombat[kThrowMove].id, target ? target : NearestTarget()); !backup.empty()) {
        QueueBackup(backup);
        return;
    }
    uint32_t action = 0;
    const bool kneeling = target && IsMajiniEnemy(target) && mem::Read(target + 0x10E0, action) && action == 0x71;
    int16_t health = 0;
    if (target && (WeskerCanThrow(target) || (kneeling && mem::Read(target + 0x1364, health) && health > 0))) {
        RequestThrowRiposte(target);
        return;
    }
    const DWORD now = GetTickCount();
    g_throwRiposteTick = now ? now : 1;
    g_throwNearest = true;
}

// The parries' Wesker moves (guard) ready before a parry asks for one from the game thread.
bool PrepareWeskerMoves() { return EnsureSetMotionHook() && EnsureLists(); }

// camera.cpp's view copy cave (game thread, the joints built): the knife at the sharpening's end (TickSharpenTurn). User, 2026-11-17: "the
// sharpening is already perfect; the problem is the end, when he looks at his work: the angle changes and the weapon rests in both hands";
// a first try turned it round the hand's own axis: "in neither hand, terrible". Read live (research/re9/live_sharpen.py): the knife's
// joint 0 is the hand's frame, its blade on its joint id 1 (6.5 cm from the wrist) along that joint's z. So over the look (frames 252-424,
// in over 252-272 and out over 404-424) the blade is laid from joint 1 towards the left hand (in it then: 13-18 cm away), turned over
// round itself as Leon turns his axe (kSharpenTurn), every joint of the knife near the grip turned about joint 1.
void SharpenKnifeFrame() {
    const uintptr_t p = g_sharpenPlayer.load(std::memory_order_relaxed);
    const uint32_t want = g_sharpenMotion.load(std::memory_order_relaxed);
    if (!p || !want) return;
    __try {
        uint32_t motion = 0;
        float frame = 0.0f;
        uintptr_t knife = 0, joints = 0, mine = 0;
        uint32_t count = 0, myCount = 0;
        if (!mem::Read(p + 0x384, motion) || (motion & 0xFFFF) != want || !mem::Read(p + 0x398, frame) || frame < 252.0f || frame > 424.0f)
            return;
        const auto smooth = [](float x) {
            x = std::clamp(x, 0.0f, 1.0f);
            return x * x * (3.0f - 2.0f * x);
        };
        const float w = smooth((frame - 252.0f) / 20.0f) * smooth((424.0f - frame) / 20.0f);
        const float roll = SharpenTurnAt(frame) * 3.14159265f / 180.0f;
        if (w <= 0.0f || !mem::Read(p + 0x2634, knife) || !knife || !mem::Read(knife + 0x318, joints) || !joints ||
            !mem::Read(knife + 0x314, count) || count == 0 || count > 64 || !mem::Read(p + 0x318, mine) || !mine ||
            !mem::Read(p + 0x314, myCount) || myCount > 0x200)
            return;
        float blade[16]{}, left[16]{}, finger1[16]{}, finger2[16]{};
        bool haveBlade = false, haveLeft = false, haveF1 = false, haveF2 = false;
        for (uint32_t i = 0; i < count && !haveBlade; ++i) {
            uint8_t id = 0xFF;
            if (mem::Read(joints + i * 0x90 + 7, id) && id == 1)
                haveBlade = mem::SafeRead(reinterpret_cast<void*>(joints + i * 0x90 + 0x50), blade, sizeof(blade));
        }
        // The left palm (user, 2026-11-17: "the blade goes on the left wrist, not into the hand"): two thirds of the way from the wrist
        // (joint 13) to the fingers' roots (43 / 46, 9 cm on).
        for (uint32_t i = 0; i < myCount && !(haveLeft && haveF1 && haveF2); ++i) {
            uint8_t id = 0xFF;
            if (!mem::Read(mine + i * 0x90 + 7, id)) continue;
            const auto at = reinterpret_cast<void*>(mine + i * 0x90 + 0x50);
            if (id == 13) haveLeft = mem::SafeRead(at, left, sizeof(left));
            else if (id == 43) haveF1 = mem::SafeRead(at, finger1, sizeof(finger1));
            else if (id == 46) haveF2 = mem::SafeRead(at, finger2, sizeof(finger2));
        }
        if (!haveBlade || !haveLeft) return;
        if (haveF1 && haveF2)
            for (int k = 12; k < 15; ++k) left[k] += 0.65f * ((finger1[k] + finger2[k]) * 0.5f - left[k]);
        // Its point raised (user, 2026-11-18: "the knife dives too far down: raise the point a few centimetres, the blade goes through the
        // hand; the alignment on the palm is right"): aimed 5 cm over the palm.
        left[13] += kSharpenPalmRise;
        const auto norm = [](float* v) {
            const float l = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
            if (l < 1e-5f) return false;
            for (int k = 0; k < 3; ++k) v[k] /= l;
            return true;
        };
        const float g[3] = { blade[12], blade[13], blade[14] };
        float axis[3] = { blade[8], blade[9], blade[10] }, to[3] = { left[12] - g[0], left[13] - g[1], left[14] - g[2] };
        if (!norm(axis) || !norm(to)) return;
        // Rodrigues turn of v round unit u by angle a.
        const auto turnBy = [](const float* u, float a, const float* v, float* out) {
            const float cs = std::cos(a), sn = std::sin(a), d = u[0] * v[0] + u[1] * v[1] + u[2] * v[2];
            const float x[3] = { u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0] };
            for (int k = 0; k < 3; ++k) out[k] = v[k] * cs + x[k] * sn + u[k] * d * (1.0f - cs);
        };
        // The alignment: the blade's axis towards the left hand, weighted.
        float hinge[3] = { axis[1] * to[2] - axis[2] * to[1], axis[2] * to[0] - axis[0] * to[2], axis[0] * to[1] - axis[1] * to[0] };
        const float hs = std::sqrt(hinge[0] * hinge[0] + hinge[1] * hinge[1] + hinge[2] * hinge[2]);
        const float align = std::atan2(hs, axis[0] * to[0] + axis[1] * to[1] + axis[2] * to[2]) * w;
        if (hs > 1e-5f)
            for (float& c : hinge) c /= hs;
        float laid[3];
        if (hs > 1e-5f) turnBy(hinge, align, axis, laid);
        else std::memcpy(laid, axis, sizeof(laid));
        const auto apply = [&](const float* v, float* out) {
            float t[3];
            if (hs > 1e-5f) turnBy(hinge, align, v, t);
            else std::memcpy(t, v, sizeof(t));
            turnBy(laid, roll, t, out);  // then turned over round the laid blade
        };
        for (uint32_t i = 0; i < count; ++i) {
            float m[16];
            const uintptr_t at = joints + i * 0x90 + 0x50;
            if (!mem::SafeRead(reinterpret_cast<void*>(at), m, sizeof(m))) continue;
            const float off[3] = { m[12] - g[0], m[13] - g[1], m[14] - g[2] };
            if (off[0] * off[0] + off[1] * off[1] + off[2] * off[2] > 30.0f * 30.0f) continue;  // the far joints (not the blade's)
            float r[3];
            for (int row = 0; row < 3; ++row) {
                apply(m + row * 4, r);
                for (int k = 0; k < 3; ++k) m[row * 4 + k] = r[k];
            }
            apply(off, r);
            for (int k = 0; k < 3; ++k) m[12 + k] = g[k] + r[k];
            mem::SafeWrite(reinterpret_cast<void*>(at), m, sizeof(m));
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

// gun_finisher.cpp: RE9's gun finisher of that kind (0 handguns, 1 two-handed, 2 magnums) on that Majini at the next render frame.
constexpr const char* kGunFinisherIds[3] = { "melee.free_re9_gun_handgun", "melee.free_re9_gun_two_handed", "melee.free_re9_gun_magnum" };
bool StartGunFinisher(int kind, uintptr_t target) {
    const int k = kind >= 0 && kind < 3 ? CombatIndex(kGunFinisherIds[kind]) : -1;
    if (k < 0 || !target) return false;
    RequestCombatMove(k, target);
    return true;
}
// gun_finisher.cpp (render thread, once a second): both sides of that kind's pair in the lists (DataDir\motions).
bool GunFinisherAvailable(int kind) {
    const int k = kind >= 0 && kind < 3 ? CombatIndex(kGunFinisherIds[kind]) : -1;
    return k >= 0 && PrepareWeskerMoves() && MoveMotion(kCombat[k].bank, kCombat[k].index) != 0 &&
           PairSlotLoaded(static_cast<uint16_t>(kCombat[k].victim));
}

// melee_tuning.cpp: a game move's hit given the table's reaction, after the game's own (which has its death) or in
// its place (`ownDeath`: a Majini left at 0 health dies here).
bool ReactToMeleeHit(uintptr_t p, uintptr_t enemy, int reaction, bool ownDeath) {
    return ReactInPlace(p, enemy, reaction, ownDeath);
}

// melee_tuning.cpp: the table's one-hit kill leaves Wesker and Jill 1 health, as the neck break.
bool KillLeavesOne(uintptr_t enemy) {
    return IsJillUnit(enemy) || IsClass(enemy, kWeskerVtable) || IsClass(enemy, kFinalWeskerVtable) ||
           IsClass(enemy, kLinWeskerVtable);
}

// melee_tuning.cpp: -1 not a move of this file, 0 a move without a hit (a dodge, a pose, a test), 2 a throw (its reaction
// is the throw), 1 an attack.
// melee_tuning.cpp: a trainer move's own damage (before the table's multiplier), -1 if not one of them.
int CombatMoveDamage(const std::string& featureId) {
    if (featureId == kCounterIds[0] || featureId == kCounterIds[1]) return Re6CounterDamage();
    for (const CombatMove& m : kCombat)
        if (featureId == m.id) return m.damage;
    return -1;
}

// camera.cpp: the trainer move player 1 plays now (its feature id), nullptr if none (render thread's state, read once).
const char* ActiveCombatMoveId() {
    const CombatMove* const move = g_active.move;
    return move ? move->id : nullptr;
}

// swaps.cpp: a trainer move that is a Leg Back or a Finisher (RE6's, the knife's throat cut, RE9's gun finishers, Josh's Finisher Front):
// a swap slot playing it keeps its priority over the weapon steal and the executions against the scenery.
bool CombatMoveIsLegBackOrFinisher(int k) {
    if (k < 0 || k >= static_cast<int>(std::size(kCombat))) return false;
    const char* const id = kCombat[k].id;
    const char* const name = kCombat[k].name;
    return std::strstr(id, "leg_back") || std::strstr(id, "finisher") || std::strstr(id, "throat_cut") || std::strstr(name, "Finisher") ||
           std::strstr(name, "Leg Back");
}

int CombatMoveKind(const std::string& featureId) {
    if (featureId == kCounterIds[0] || featureId == kCounterIds[1]) return 1;
    if (featureId == kPerfectParryId) return 1;  // no hit window, but its damage set in the table (given by the knife parry)
    for (int k = 0; k < static_cast<int>(std::size(kCombat)); ++k) {
        if (featureId != kCombat[k].id) continue;
        // A pair too (the RE4 ones, Josh's counter): its synchronised side is its reaction.
        if (ThrowMove(k) || k == kThrow2Move || kCombat[k].reaction == Reaction::Thrown || kCombat[k].victim >= 0) return 2;
        const CombatMove& m = kCombat[k];
        return m.damage <= 0 || (m.from > m.to && m.from2 > m.to2) ? 0 : 1;
    }
    return -1;
}

// An attack's shortcut during a move of player 1 (user, 2026-10-30: the neck break's key pressed again during it played
// it again, in a loop until its animation ended): his melee moves (0x30..0x4D, 0x6F) and the game's dodges (0x50..0x55)
// play to their end; the trainer's carrier 0x81 and the Reunion moves 0xAC / 0xAD are refused by FreePlayer1 already
// (0x80 and above). The trainer's own chains (parries' ripostes, automatic dodges) do not go through the shortcuts.
bool Player1MovePlaying() {
    const uintptr_t p = actors::InGame() ? actors::Player(0) : 0;
    uint32_t action = 0;
    return p && mem::Read(p + 0x10E0, action) &&
           ((action >= 0x30 && action <= 0x4D) || action == 0x6F || (action >= 0x50 && action <= 0x55));
}

// swaps.cpp: the dodge styles' moves, by their option id.
// swaps.cpp, the SetMotion hook (game thread): while he is down, what the game asks on these layers is RE6's (user, 2026-11-08: "images in conflict",
// the game's aim, fire and small layer 7 motions each shown for a frame until the tick put RE6's back); during RE6's dodges, nothing on layer 7.
uint32_t Re6GroundMotion(uintptr_t unit, uint32_t layer, uint32_t motion, uint32_t& start) {
    if (unit != actors::Player(0)) return motion;
    // The alternative knife's blow in the aim (layers 0-2: 0x51D / 0x51E / 0x51C) becomes Leon's (level / up / low).
    if (layer <= 2 && g_leonAltSlash.load(std::memory_order_relaxed) && LeonSlashKnife(PlayerHeldItem(unit))) {
        static constexpr uint32_t kGameSlash[3] = { 0x51D, 0x51E, 0x51C };
        static constexpr uint16_t kLeonSlash[3] = { 0x02, 0x06, 0x04 };  // layer 1 is the pitch's upper side (user: "the two are swapped")
        if ((motion & 0xFFFF) == kGameSlash[layer])
            if (const uint32_t leon = MoveMotion(kRe4LeonBank, kLeonSlash[layer])) return leon;
    }
    if (g_re6Ground) {
        if (layer == 7) {
            const uint32_t ours = g_re6Layer7.load(std::memory_order_relaxed);
            if (!ours) return motion;
            if (g_re6Ground == 3 && g_re6SlideFrame > 0.0f) {
                std::memcpy(&start, &g_re6SlideFrame, sizeof(start));
            } else if (g_re6Ground == 1 || g_re6Ground == 2) {  // a shot while he crawls (or is ducked): the legs go on where they were
                uint16_t current = 0;
                float frame = 0.0f;
                const uintptr_t record = unit + 0x380 + 7 * 0xE0;
                if (mem::Read(record + 4, current) && current == ours && mem::Read(record + 0x18, frame)) std::memcpy(&start, &frame, sizeof(start));
            }
            return ours;
        }
        if (layer <= 2 && g_re6Ground != 2 && !Re6UpperBodyIsGames(unit)) {
            const uint32_t ours = g_re6Upper[layer].load(std::memory_order_relaxed);
            if (ours && g_re6Ground == 3 && g_re6LayeredWhich == 4 && g_re6SlideFrame > 0.0f) std::memcpy(&start, &g_re6SlideFrame, sizeof(start));
            return ours ? ours : motion;
        }
        return motion;
    }
    if (layer == 7 && PlayerInWeskerMove(unit) && g_active.move && g_active.move->bank == kRe6EvadeBank && g_active.move->index <= 5) return 0xFFFF;
    // A walk diagonal on the leg layer (TickCrouchWalk): the game's own request there (at every action change) goes on with it at its frame
    // (user, 2026-11-14: "sometimes one frame of the high pose instead of the low one": the game's own pose shown until the next tick).
    if (layer == 7) {
        const uint32_t diag = g_diagLayer7.load(std::memory_order_relaxed);
        uint16_t current = 0;
        float frame = 0.0f;
        const uintptr_t record = unit + 0x380 + 7 * 0xE0;
        if (diag && mem::Read(record + 4, current) && current == (diag & 0xFFFF) && mem::Read(record + 0x18, frame)) {
            std::memcpy(&start, &frame, sizeof(start));
            return diag;
        }
    }
    return motion;
}

bool Re6OnGround() { return g_re6Ground != 0; }
// action_log.cpp: lying on RE6's ground (after a slide, a roll, a dive, a fall) or sliding under the aim - not ducked.
bool Re6LyingDown() { return g_re6Ground == 1 || g_re6Ground == 3; }

// swaps.cpp, the SetMotion hook (game thread): crouched out of the aim, the game's idle and walks on layers 0-2 (the walk's two turning
// layers too) become RE4 remake's crouched ones: idle 0x00, forward 0x02, back 0x06, left 0x03, right 0x04 (the move swaps' actions).
uint32_t Re4rCrouchRemap(uintptr_t unit, uint32_t layer, uint32_t motion, uint32_t& blend) {
    if (layer > 2 || unit != actors::Player(0)) return motion;
    // Also under the descent's fade-out (transition 3), the game's body already going into the crouched walk under it.
    if (!g_crouchWalk.load(std::memory_order_relaxed) || (g_re6Ground && g_crouchShift != 3)) return motion;
    uint32_t action = 0;
    if (!mem::Read(unit + 0x10E0, action)) return motion;
    int index = -1;
    switch (action) {
    case 0x00: case 0x01: index = 0; break;
    case 0x02: case 0x05: index = 1; break;  // 0x05: RE6's locomotion moves him through the run action
    case 0x06: index = 2; break;
    case 0x03: index = 3; break;
    case 0x04: index = 4; break;
    default: return motion;
    }
    // Walking: the way he goes against his facing, eight ways (user, 2026-11-13: "out of the aim he walks forward or back in the
    // diagonals"); TickCrouchWalk asks the action again when it changes.
    // (The diagonals on the leg layer only: TickCrouchWalk.)
    g_crouchWalkShown = index;
    const uint32_t ours = Re4rCrouchMotion(static_cast<uint16_t>(index), true);
    if (ours && GetTickCount64() < g_crouchBlendUntil.load(std::memory_order_relaxed)) {
        const float frames = kCrouchBlend;  // sinking into the crouch progressively
        std::memcpy(&blend, &frames, sizeof(blend));
    }
    return ours ? ours : motion;
}

bool Re4rWalkDiagonalsOn() { return g_walkDiagonals.load(std::memory_order_relaxed); }

// swaps.cpp: no dodge while crouched out of the aim (the crouch key stands him up).
bool CrouchWalking() { return g_crouchWalk.load(std::memory_order_relaxed) && !g_re6Ground; }
// Research (user, 2026-11-13: "the fades still do not work, nor the diagonals"): ducked in RE4 remake's crouch or getting up.
bool CrouchLegsResearch() { return g_re6Ground == 2 && (g_crouchWalk.load(std::memory_order_relaxed) || g_crouchShift); }
int Re6GroundState() { return g_re6Ground; }
// movement.cpp's upper overlay: a motion of re6_evade.lmt as (bank << 8) | slot in player 1's lists (0 when it cannot play).
uint32_t Re6EvadeMotion(uint16_t slot) { return MoveMotion(kRe6EvadeBank, slot); }

// RE6's slide down a ledge (user, 2026-11-19: "if I am sliding and hit a zone where a climb-down prompt would show if I were not aiming, the
// game plays RE6's slide down by itself: RE6 has a special animation sliding down that uses no prompt"). The game's climb down: prompt kind
// 0x27 of the players' prompt table (built on the stack at VA 0xB7D7BC: kind, ..., handler VA 0xB6C890, condition VA 0xB5CF90), its
// condition cdecl(?, player index) -> bool reading his ledge probe block (+0x2B50 bit 0x400: the wall's collision says "climb down"; +0x2AB0 /
// +0x2AB4 / +0x2AC8 set; the floor below +0x2B24 low enough) - filled every frame whatever he does, the prompt only hidden while aiming. Its
// handler cdecl(owner, player index, ...) copies the edge (+0x2E10 the wall point at his height, +0x2E20 its yaw, +0x2E24 the drop) and asks
// action 0x2C pl_act_bump_down (its init VA 0xC8D790 puts him 40 cm from the edge's wall in 0.1 s, facing it; it plays pl00action 0x4B, 1 m
// down, and ends with it). While RE6's slide plays (the whole-body one or its legs under the aim, frames 4-75), the condition is asked every
// frame on the game thread; met, the handler is called and its motion 0x14B becomes RE6's (re6_evade.lmt 72 / 73: BhB 32 off the ledge into a
// crouch, then BhA 9A up: tools/import_re6_motions.py ledge_slides).
// Higher edges (user, 2026-11-19: "the slide does not work", logged: a climb-down edge 260 cm high, refused by that condition, which takes
// 153 cm at most - [VA 0x11B27B4] +0x338 150 + +0x340 3): the game's jump down instead (kind 0x25, condition VA 0xB5CE70: the same edge
// bit, deeper; handler VA 0xB6C700 asks action 0x2A pl_act_jump_down, playing pl00action 0x4D - a jump then a fall - and 0x4E once he lands):
// its 0x4D becomes the slide off the edge into RE6's fall (re6_evade 74 / 75), its 0x4E RE6's landing (76).
std::atomic<bool> g_slideDownOn{ false };
std::atomic<DWORD> g_slideDownTick{ 0 };  // the climb down asked from a slide: its motion ours (Re6SlideDownMotion)
std::atomic<bool> g_slideDownTwoHands{ false };
std::atomic<bool> g_slideDownJump{ false };  // the jump down (higher edge): its fall and its landing ours
constexpr uint16_t kLedgeSlideSlot = 72;  // re6_evade.lmt: 72 one hand, 73 two hands; 74 into a fall (75 was the same motion: now the
                                          // women's low ready, movement.cpp), 76 its landing
constexpr uint16_t kLedgeFallSlot = 74, kLedgeLandingSlot = 76;
constexpr uintptr_t kClimbDownCondition = 0x75CF90, kClimbDownHandler = 0x76C890;  // RVAs
constexpr uintptr_t kJumpDownCondition = 0x75CE70, kJumpDownHandler = 0x76C700;    // RVAs
// The jump down looks for the floor only from its motion's frame [[VA 0x11B27B4] + 0x170] (50; a woman's +0x174, 60: its update VA 0xC7D920)
// - RE5's jump stays on the edge until frame 36 - and lands when the floor is within 20 cm under him (+0x8C). Our slide leaves the edge at
// once (user, 2026-11-19: "I fell too low, through the floor": logged, it landed at frame 50, 10 m down): those two frames lowered to
// kSlideJumpFloorFrom while the jump down asked from a slide plays, given back after - once past the edge (from frame 4 it found the
// ledge's top under him and landed there: user, "it lands on the ledge I started from"); RE6's seated slide off a high edge goes 53 cm on
// first (tools/import_re6_motions.py ledge_falls).
constexpr float kSlideJumpFloorFrom = 13.0f;  // RE6's seated slide off a high edge: past it by then (CoA A8 frame 41)
float g_jumpFloorFrom[2] = { -1.0f, -1.0f };  // game thread: the game's own, kept while lowered
void RestoreJumpFloorFrame() {
    uintptr_t params = 0;
    if (g_jumpFloorFrom[0] < 0.0f || !mem::Read(reinterpret_cast<uintptr_t>(mem::Rva(0xDB27B4)), params) || !params) return;
    mem::Write(params + 0x170, g_jumpFloorFrom[0]);
    mem::Write(params + 0x174, g_jumpFloorFrom[1]);
    LOG("re6 slide down: the jump down's floor search from frame %.0f / %.0f again", g_jumpFloorFrom[0], g_jumpFloorFrom[1]);
    g_jumpFloorFrom[0] = g_jumpFloorFrom[1] = -1.0f;
}
// quick_knife.cpp's HookQuery (game thread).
void Re6SlideDownTick() {
    static DWORD jumpSince = 0;  // the jump down asked from a slide: the floor search's frame lowered until it is over
    const uintptr_t p = actors::InGame() ? actors::Player(0) : 0;
    uint32_t action = 0, m0 = 0, m7 = 0;
    float f0 = 0.0f, f7 = 0.0f;
    if (p) mem::Read(p + 0x10E0, action);
    if (g_jumpFloorFrom[0] >= 0.0f && (!p || (action != 0x2A && GetTickCount() - jumpSince > 300) || GetTickCount() - jumpSince > 8000))
        RestoreJumpFloorFrame();
    if (!g_slideDownOn.load(std::memory_order_relaxed)) return;
    // Once per slide (user, 2026-11-19: logged, the handler called 20 times in a frame - this runs at every pad query): not again while its
    // climb / jump down starts.
    if (const DWORD asked = g_slideDownTick.load(); (asked && GetTickCount() - asked < 1500) || action == 0x2A || action == 0x2C) return;
    if (!p || !mem::Read(p + 0x384, m0) || !mem::Read(p + 0x398, f0) || !mem::Read(p + 0x380 + 7 * 0xE0 + 4, m7) ||
        !mem::Read(p + 0x380 + 7 * 0xE0 + 0x18, f7))
        return;
    m0 &= 0xFFFF;
    m7 &= 0xFFFF;
    float frame = -1.0f;
    const char* how = nullptr;
    if (action == 0x81) {  // the whole-body slide (a tap, or the aim let go): re6_evade 4, 50 (two hands), 57 (knife), 58 (grenades)
        for (const uint16_t slot : { 4, 50, 57, 58 })
            if (m0 == (Re6EvadeMotion(slot) & 0xFFFF)) frame = f0, how = "the whole-body slide";
    } else if (g_re6Ground == 3 && g_re6LayeredWhich == 4) {  // its legs under the aim: re6_evade 18 / 19
        for (const uint16_t slot : { 18, 19 })
            if (m7 == (Re6EvadeMotion(slot) & 0xFFFF)) frame = f7, how = "the slide under the aim";
    }
    static float lastFrame = 0.0f;
    static bool toldWall = false;
    static float lastDist = 1e9f;  // his distance to the edge's wall, the last time it got smaller
    static DWORD nearerAt = 0;
    if (frame < 0.0f) {
        toldWall = false;
        lastDist = 1e9f;
        return;
    }
    if (frame < lastFrame) toldWall = false, lastDist = 1e9f;  // a new slide
    lastFrame = frame;
    if (frame < 4.0f || frame > 75.0f) return;
    const int index = actors::SlotOf(p);
    if (index < 0) return;
    bool can = false, jump = false;
    __try {
        can = reinterpret_cast<bool(__cdecl*)(uintptr_t, int)>(mem::Rva(kClimbDownCondition))(0, index);
        if (!can) jump = can = reinterpret_cast<bool(__cdecl*)(uintptr_t, int)>(mem::Rva(kJumpDownCondition))(0, index);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return;
    }
    uint32_t flags = 0;
    float drop = 0.0f, y = 0.0f;
    bool edge = mem::Read(p + 0x2B50, flags) && (flags & 0x400) && mem::Read(p + 0x2B24, drop) && mem::Read(p + 0x34, y);
    // A jump across a gap (user, 2026-11-19: "at a 'Sauter' prompt the slide cannot go down; the same descent there, no other animation"):
    // the prompt kind 0x24 (+0x2B50 bit 0x800 the 3 m jump, condition VA 0xB5CDB0, handler VA 0xB6C5A0 -> action 0x28; bit 0x40000 the 4 m
    // one, VA 0xB5CE10 / VA 0xB6C650 -> 0x29). With a floor found below the edge (+0x2AC8 set, the probe's +0x2B24 1.53 to 15 m under him: a
    // gap over the void is left alone), the jump down's handler there (its condition alone wants the climb-down bit).
    bool gap = false;
    if (!can && (flags & (0x800 | 0x40000))) {
        uint32_t below = 0;
        float floorY = 0.0f;
        if (mem::Read(p + 0x2AC8, below) && mem::Read(p + 0x2B24, floorY) && mem::Read(p + 0x34, y)) {
            if (below && y - floorY > 153.0f && y - floorY < 1500.0f) {
                gap = jump = can = edge = true;
                drop = floorY;
            } else if (!toldWall) {
                toldWall = true;
                LOG("re6 slide down: a jump across ahead at %s frame %.0f (bits %X), no floor to go down to (+0x2AC8 %X, +0x2B24 %.0f cm below)",
                    how, frame, flags, below, y - floorY);
            }
        }
    }
    if (!can) {
        // Research: a climb-down wall in front that both conditions refused (once a slide).
        if (!toldWall && edge) {
            toldWall = true;
            LOG("re6 slide down: a climb-down edge ahead at %s frame %.0f but the game's conditions refused it (its floor %.0f cm below)", how,
                frame, y - drop);
        }
        return;
    }
    // At the edge itself (user, 2026-11-19: "it starts as soon as the prompt would show; rather when I am at the very edge: it jumps a few cm
    // from the edge to the descent"): the climb / jump down's init puts him kSlideDownEdge from the edge's wall (its point +0x2AD0, ahead of
    // him at his height) in 0.1 s - so not before he is that near, or no longer getting nearer (the slide stopped short of it).
    constexpr float kSlideDownEdge = 42.0f;
    float wall[3]{}, at[3]{}, edgeDist = -1.0f;
    const DWORD now = GetTickCount();
    if (mem::SafeRead(reinterpret_cast<void*>(p + 0x2AD0), wall, sizeof(wall)) && mem::SafeRead(reinterpret_cast<void*>(p + 0x30), at, sizeof(at))) {
        edgeDist = std::hypot(wall[0] - at[0], wall[2] - at[2]);
        if (edgeDist < lastDist - 0.3f) {
            lastDist = edgeDist;
            nearerAt = now;
        }
        if (edgeDist > kSlideDownEdge && now - nearerAt < 80 && frame < 75.0f) return;  // still coming nearer
    }
    g_slideDownTwoHands = Re6WeaponTwoHanded(p);
    g_slideDownJump = jump;
    g_slideDownTick = now ? now : 1;
    uintptr_t params = 0;
    if (jump && g_jumpFloorFrom[0] < 0.0f && mem::Read(reinterpret_cast<uintptr_t>(mem::Rva(0xDB27B4)), params) && params &&
        mem::Read(params + 0x170, g_jumpFloorFrom[0]) && mem::Read(params + 0x174, g_jumpFloorFrom[1])) {
        mem::Write(params + 0x170, kSlideJumpFloorFrom);
        mem::Write(params + 0x174, kSlideJumpFloorFrom);
        jumpSince = now;
    }
    __try {
        reinterpret_cast<void(__cdecl*)(uintptr_t, int, uintptr_t, uintptr_t, uintptr_t)>(mem::Rva(jump ? kJumpDownHandler : kClimbDownHandler))(
            0, index, 0, 0, 0);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_slideDownTick = 0;
        LOG("re6 slide down: the %s's handler faulted", jump ? "jump down" : "climb down");
        return;
    }
    uint32_t after = 0;
    mem::Read(p + 0x10E0, after);
    LOG("re6 slide down: %s %.0f cm ahead at %s frame %.0f, its floor %.0f cm below: the game's %s asked (action %X -> %X)",
        gap ? "a jump across's edge" : "an edge", edgeDist, how, frame, edge ? y - drop : -1.0f, jump ? "jump down" : "climb down", action, after);
    if (after != (jump ? 0x2Au : 0x2Cu)) g_slideDownTick = 0;
}
// swaps.cpp's SetMotion hook: the climb down asked from a slide plays RE6's slide down (its blend and mode the game's: mirrored for a left-handed
// player as the game's own).
uint32_t Re6SlideDownMotion(uintptr_t unit, uint32_t layer, uint32_t motion) {
    const uint32_t asking = motion & 0xFFFF;
    if (layer != 0 || (asking != 0x14B && asking != 0x14D && asking != 0x14E) || !unit || unit != (actors::InGame() ? actors::Player(0) : 0))
        return motion;
    const DWORD asked = g_slideDownTick.load();
    const bool jump = g_slideDownJump.load();
    if (!asked || (asking == 0x14B) == jump) return motion;
    uint32_t action = 0;
    mem::Read(unit + 0x10E0, action);
    // The jump down's landing comes after its fall, whatever its length: kept while the action is still the jump down's.
    if (asking == 0x14E ? action != 0x2A || GetTickCount() - asked > 8000 : GetTickCount() - asked > 1000) return motion;
    if (asking != 0x14D) g_slideDownTick = 0;
    const uint16_t slot = asking == 0x14E   ? kLedgeLandingSlot
                          : asking == 0x14D ? kLedgeFallSlot
                                            : static_cast<uint16_t>(kLedgeSlideSlot + (g_slideDownTwoHands.load() ? 1 : 0));
    const uint32_t ours = Re6EvadeMotion(slot);
    LOG("re6 slide down: the climb down's motion %X -> %X (re6_evade %u)", motion & 0xFFFF, ours, slot);
    return ours ? ours : motion;
}
// A left-handed player's moves play mirrored (the game gives them mode 0x100: trainer.log 2026-11-10, "trainer move motion ... mode 144,
// hand 1"), so a side chosen from the direction is the other side's move (user: "left-handed, the getup directions are inverted: going
// left Chris gets up to the right"). His handedness byte P+0x1AF9 (1 left).
void Player1MoveDirection(float& forward, float& left) {
    Player1BodyDirection(forward, left);
    const uintptr_t p = actors::InGame() ? actors::Player(0) : 0;
    uint8_t hand = 0;
    if (p && mem::Read(p + 0x1AF9, hand) && hand == 1) left = -left;
}
// quick_knife.cpp's button queries: lying or ducked, the game gets no direction (user, 2026-11-10: with an ammunition box on the ground "he
// does not really aim, so he keeps the RE6 moves: he pivots towards the direction instead of strafing"); the crawl reads them raw.
bool Re6GroundHoldsPlayer() { return g_re6Ground == 1 || (g_re6Ground == 2 && !g_riseFree.load(std::memory_order_relaxed)); }

// parry.cpp: the RE6 parry's riposte `which` (0 Piers, 1 Chris, 2 Jake, 3 Leon, 4 Ada, 5 the bayonet's - Piers's without a two-handed
// weapon, user: "otherwise it needs a back-up like Piers's counter") on the attacker, the next frame.
// parry.cpp (game thread): a parry fired; the trainer's move playing is cut (user, 2026-11-09: "if the parry fires, the move playing
// is cut"): his action back to free at once (the riposte's own request comes after it), the move's state dropped on the render
// thread (TickParryCut), the riposte allowed from the carrier action meanwhile (StartCombatMove's afterCut).
void CutMoveForParry() {
    const DWORD now = GetTickCount();
    g_parryAt = now ? now : 1;
    const uintptr_t p = actors::InGame() ? actors::Player(0) : 0;
    const CombatMove* const move = g_active.move;
    // A move started a moment ago is cut too, its carrier action not seen yet (the RE6 melee's first blow from the same press).
    if (!p || !move || (!PlayerInWeskerMove(p) && static_cast<int32_t>(now - g_active.start) > 250)) return;
    LOG("wesker moves: %s cut by the parry", move->name);
    g_parryCutStart = g_active.start;
    g_parryCut = now ? now : 1;
    g_parryCutAsked = true;
    RequestPlayer(p, 0x00);
}

bool PlayRe6Sweep(uintptr_t target) {
    if (!target) return false;
    RequestCombatMove(kRe6Sweep, target);
    return true;
}

// player.cpp's attached-matrix hook: RE6's weapon joint of move `index` at `frame` of `motion` (that move's, played from bank 8), its
// rotation and position in the hand's frame, linear between the frames.
bool Re6WeaponJointAt(int index, uint32_t motion, float frame, float (&q)[4], float (&t)[3]) {
    if (index < 0 || (motion & 0xFF) != static_cast<uint32_t>(index) || ((motion >> 8) & 0xFF) != static_cast<uint32_t>(kJill2ActBank))
        return false;
    const WeaponJointFrames* w = WeaponJointFor(index);
    if (!w) return false;
    const int last = static_cast<int>(w->frames.size()) - 1;
    const float at = std::clamp(frame, 0.0f, static_cast<float>(last));
    const int a = static_cast<int>(at), b = std::min(a + 1, last);
    const float s = at - static_cast<float>(a);
    const auto& ka = w->frames[a];
    const auto& kb = w->frames[b];
    float n = 0.0f;
    for (int i = 0; i < 4; ++i) {
        q[i] = ka[i] + (kb[i] - ka[i]) * s;
        n += q[i] * q[i];
    }
    n = n > 0.0f ? 1.0f / std::sqrt(n) : 0.0f;
    for (float& c : q) c *= n;
    for (int i = 0; i < 3; ++i) t[i] = ka[4 + i] + (kb[4 + i] - ka[4 + i]) * s;
    return n > 0.0f;
}

// RE6's special counters (user, 2026-11-10): an RE6 parry on a Majini swinging a one-handed weapon (cEm10ActAtkOneHand /
// AtkDashOneHand: a machete, a hatchet, a sickle) plays the machete disarm, on one striking with its gun's butt (cEm10ActAtkGunBlow,
// the only melee blow of a Majini with a gun) the gun counter. "Contres spéciaux de RE6 (Majini armés)" (Parade, on by default).
std::atomic<bool> g_specialCounters{ true };
// Per character (user, 2026-12-01): player 1's row copied into g_specialCounters / g_disarmRushOnly each frame.
std::atomic<bool> g_specialCountersOf[kMaxSettingsRows], g_disarmRushOnlyOf[kMaxSettingsRows];
// "Désarmement au couteau : seulement sur les ruées" (user, 2026-11-12: "the counter against the knives refused on the normal attacks, RE6's
// normal counter there; the knife counter only on a knife rush - sometimes the enemy rushes and strikes at the end of it"): the machete
// disarm on cEm10ActAtkDashOneHand only.
std::atomic<bool> g_disarmRushOnly{ true };

// A Majini's action in progress, its class (cEm10Act...): nullptr if none.
const char* EnemyActionClass(uintptr_t target) {
    uint32_t action = 0, count = 0;
    uintptr_t table = 0, object = 0;
    if (!target || !mem::Read(target + 0x10E0, action) || !mem::Read(target + 0x10D0, count) || action >= count || count > 0x200 ||
        !mem::Read(target + 0x10DC, table) || !table || !mem::Read(table + 4 * action, object) || !object)
        return nullptr;
    return UnitClassName(object);
}

// A Majini's rush (read live 2026-11-12 in uEm10's action table: AtkDashOneHand 0x31, AtkDashStunRod 0x33, AtkDashBothHand 0x37,
// AtkDashBomb 0x56, AtkTorchDash 0x5E, AtkPlagaHeadDash 0x69, DashCatch 0x98; AtkShieldTackle 0x5B).
bool RushClass(const char* cls) {
    return cls && (std::strstr(cls, "Dash") != nullptr || std::strcmp(cls, "cEm10ActAtkShieldTackle") == 0);
}

const char* SpecialCounterFor(uintptr_t target, const char* cls);  // below

// parry.cpp: "Parade RE6 : balayage contre les ruées" (user, 2026-11-12: "RE6 had a sweep, to play on the rushes - and on a rush only the
// normal counter ever plays"; then "RE6's sweep must be used on every rush, but with the knife counter on the knife rushes only, ignore
// the knife rushes for the sweep and give them the knife counter"): a Majini rushing; its blade's rush left to the machete disarm only
// with "Désarmement au couteau : seulement sur les ruées".
bool RushTravelled(uintptr_t enemy, float cm);  // licker.cpp

// parry.cpp, "Parade RE6 : balayage contre les saisies": its grab is a dash grab that has run at least 60 cm.
bool Re6GrabRushed(uintptr_t target) {
    if (!target || !IsMajiniEnemy(target)) return false;
    const char* cls = EnemyActionClass(target);
    const bool rushed = cls && std::strcmp(cls, "cEm10ActDashCatch") == 0 && RushTravelled(target, 60.0f);
    LOG("wesker moves: %08X's grab (%s) %s", static_cast<unsigned>(target), cls ? cls : "?", rushed ? "ran at him: the sweep" : "on the spot: the normal counter");
    return rushed;
}

bool Re6RushForSweep(uintptr_t target) {
    if (!target || !IsMajiniEnemy(target)) return false;
    const char* cls = EnemyActionClass(target);
    if (!RushClass(cls)) return false;
    // A rush that has not run is a grab or a blow on the spot (user, 2026-11-12: "the sweep takes every grab for a rush"; a dash grab asked
    // at arm's length - the AI's, or "Ruées des Majini plus fréquentes" - moves 20 cm): the normal counter.
    if (!RushTravelled(target, 60.0f)) {
        LOG("wesker moves: %08X's %s has not rushed (under 60 cm): the normal counter", static_cast<unsigned>(target), cls);
        return false;
    }
    const char* special = g_disarmRushOnly.load(std::memory_order_relaxed) ? SpecialCounterFor(target, cls) : nullptr;
    const bool disarm = special && std::strcmp(special, "melee.free_re6_common_machete_counter") == 0;
    LOG("wesker moves: %08X rushes (%s)%s", static_cast<unsigned>(target), cls, disarm ? ": the machete disarm instead of the sweep" : "");
    return !disarm;
}

bool PlaySpecialCounter(uintptr_t player, uintptr_t target) {
    if (!player || !target || !g_specialCounters.load(std::memory_order_relaxed) || !IsMajiniEnemy(target)) return false;
    const char* id = SpecialCounterFor(target, EnemyActionClass(target));
    if (!id) return false;
    RequestCombatMove(CombatIndex(id), target);
    return true;
}

// The special counter `target`'s blow gets (`cls` its action's class), nullptr if none.
const char* SpecialCounterFor(uintptr_t target, const char* cls) {
    if (!target || !cls || !g_specialCounters.load(std::memory_order_relaxed) || !IsMajiniEnemy(target)) return nullptr;
    // Its weapon (+0x1B6C, an item uWpXX on its joint 8 right hand or 13 left; read live 2026-11-10). The machete disarm only on the blades
    // the user named ("ignore the axes and the bottles, keep only the knives and the sickles"): uWp55 the knife (seen on the user's prompt
    // target), uWp51 the sickle (the user's parry of 22:06:42).
    uintptr_t weapon = 0;
    const char* held = mem::Read(target + 0x1B6C, weapon) && weapon ? UnitClassName(weapon) : nullptr;
    const bool blade = held && (std::strcmp(held, "uWp55") == 0 || std::strcmp(held, "uWp51") == 0);
    // The bottle (uWp5a: the user's stomp prompt target, in its left hand; its archive holds the broken pieces wp5a01 / 02): the gun
    // counter (user, 2026-11-10: "for the bottle enemies, play the gun counter; the mirror if it holds the bottle in its left hand").
    const bool bottle = held && std::strcmp(held, "uWp5a") == 0;
    const bool oneHand = std::strcmp(cls, "cEm10ActAtkOneHand") == 0 || std::strcmp(cls, "cEm10ActAtkDashOneHand") == 0;
    // The axe (uWp50, and uWp69 its model), the club (uWp72) and the wrench (uWp73), read live on the user's Majini (2026-11-10: "the enemy
    // in front of me has an axe", "club just in front", "wrench next to me"): RE6's two counters against the armed zombies, one or the
    // other at random, on any swing with them (a one- or two-handed blow).
    const bool club = held && (std::strcmp(held, "uWp50") == 0 || std::strcmp(held, "uWp69") == 0 || std::strcmp(held, "uWp72") == 0 ||
                               std::strcmp(held, "uWp73") == 0);
    const bool swing = std::strncmp(cls, "cEm10ActAtk", 11) == 0 && std::strstr(cls, "Hand") != nullptr;
    const bool rushOnly = g_disarmRushOnly.load(std::memory_order_relaxed);
    const bool disarm = blade && (rushOnly ? std::strcmp(cls, "cEm10ActAtkDashOneHand") == 0 : oneHand);
    const char* id = disarm                                                      ? "melee.free_re6_common_machete_counter"
                     : std::strcmp(cls, "cEm10ActAtkGunBlow") == 0 || (oneHand && bottle) ? "melee.free_re6_common_gun_counter"
                     : swing && club ? (GetTickCount() / 7 % 2 ? "melee.free_re6_common_club_counter_2" : "melee.free_re6_common_club_counter_1")
                                     : nullptr;
    LOG("wesker moves: %08X attacks with %s holding %s: %s%s", static_cast<unsigned>(target), cls, held ? held : "nothing",
        id ? id : "no special counter", blade && oneHand && !disarm ? " (a blade's plain blow: the disarm on its rushes only)" : "");
    return id;
}

// ---- The knife parry's riposte (user, 2026-11-12: "replace the knife riposte's attack_knife_flying with the perfect parry of Leon's Remake
// list; that placeholder drew the knife natively, the Remake's does not: force the knife in hand, or the sheath's if none is in hand, and
// only if the sheath really holds a knife, else refused; its damage from the free melee table only on a parry against a bare-handed
// enemy, none against an armed one").
// parry.cpp: the knife parry can riposte - a knife in hand, or a knife in the sheath (grid 9).
bool ParryKnifeReady(uintptr_t p) {
    if (!p) return false;
    if (IsKnifeItem(PlayerHeldItem(p))) return true;
    for (int k = 0; k < 24; ++k) {
        const uintptr_t record = p + 0x21A4 + 0x30 * k;
        uint32_t id = 0, grid = 0;
        uint8_t inUse = 0;
        if (mem::Read(record + 0x29, inUse) && inUse && mem::Read(record + 0x18, grid) && grid == 9 && mem::Read(record + 4, id))
            return (id & 0xFFFF) != 0 && IsKnifeItem(static_cast<uint16_t>(id & 0xFFFF));
    }
    return false;
}

// parry.cpp: Leon's perfect parry on the attacker (0: where he faces), at the next render frame, chained (no stamina).
bool PlayPerfectParry(uintptr_t attacker) {
    const int k = CombatIndex(kPerfectParryId);
    if (k < 0) return false;
    RequestCombatMove(k, attacker);
    g_moveRequestChained = true;
    g_parryCancelPrev = true;  // a key held from before is no press to cancel it
    g_parryCancelPress = 0;
    return true;
}

// parry.cpp, at the knife parry: the perfect parry's damage on its attacker - the table's row (damage x the move's 100, critical,
// one-hit kill) on a bare-handed one, nothing on an armed one. Its state stays the parry's (no reaction) unless it dies.
void PerfectParryDamage(uintptr_t p, uintptr_t enemy, bool armed) {
    const int k = CombatIndex(kPerfectParryId);
    int16_t health = 0;
    if (k < 0 || !p || !enemy || !mem::Read(enemy + 0x1364, health) || health <= 0) return;
    if (armed) {
        LOG("wesker moves: perfect parry on the armed %s %08X: no damage", UnitClassName(enemy), static_cast<unsigned>(enemy));
        return;
    }
    const CombatMove& move = kCombat[k];
    MoveTuning tuning;
    int damage = move.damage;
    if (GetMoveTuning(move.id, tuning)) {
        damage = static_cast<int>(static_cast<float>(damage) * tuning.damage + 0.5f);
        if (tuning.critical >= 0.0f && RollPercent(tuning.critical)) damage = QueueHeadBlow(enemy) ? health : damage * 5;
        if (tuning.kill) damage = health;
    }
    damage = std::clamp(damage, 0, 32767);
    if (!damage) return;
    const int16_t dealt = LinWeskerDamage(enemy, static_cast<int16_t>(damage));
    int16_t left = WeskerKeepsHealth(enemy) || JillKeepsHealth(enemy) ? health : static_cast<int16_t>(std::max(0, health - dealt));
    const bool majini = IsMajiniEnemy(enemy) && !BigEnemyClass(enemy);
    if (left < 1 && !majini) left = 1;  // its death needs the game's hit: left to the next one
    mem::Write(enemy + 0x1364, left);
    uint8_t pad = 0;
    if (mem::Read(p + 0x2D9C, pad)) mem::Write<int32_t>(enemy + 0x136C, pad);
    if (left < 1) {
        NoteTrainerMeleeKill(enemy);
        MajiniDieNow(enemy);
    }
    LOG("wesker moves: perfect parry on the bare-handed %s %08X: health %d -> %d", UnitClassName(enemy), static_cast<unsigned>(enemy),
        health, left);
}

// swaps.cpp: the move about to be asked comes from a game prompt (a melee swap), for its "Sans invincibilité (natif)" box.
void MarkNativeTrigger() {
    const DWORD tick = GetTickCount();
    g_nativeTriggerTick = tick ? tick : 1;
}

// movement.cpp's walk during actions: Leon's perfect parry playing (user, 2026-11-12: "you can move during the parry: with the walk during
// actions on, let me move as during Wesker's counter").
// The knife repair's reload too (user, 2026-11-12: "the reload animation freezes me in place though the walk during actions is on").
bool PerfectParryPlaying() {
    const uintptr_t p = actors::InGame() ? actors::Player(0) : 0;
    const CombatMove* const m = g_active.move;
    return p && m && (std::strcmp(m->id, kPerfectParryId) == 0 || std::strcmp(m->id, "melee.free_knife_repair_anim") == 0) &&
           PlayerInWeskerMove(p);
}

// knife_icon.cpp, "Réparer le couteau en main (recharger)": its animation (the handgun's reload, the knife in hand), no stamina.
bool PlayKnifeRepairMove() { return StartCombatMove(kKnifeRepairMove, 0, true); }
// knife_icon.cpp: the part of the repair's reload played so far (0-1), -1 when it does not play (over, or cut by a blow).
// movement.cpp: the part of Leon's perfect parry played (0-1), -1 when it does not play (user, 2026-11-17: "RE6's moves accepted from 15 %
// of it, not the animation cut at the slightest move": from there it is taken as a reload by the RE6 locomotion).
float PerfectParryProgress() {
    const uintptr_t p = actors::InGame() ? actors::Player(0) : 0;
    return p && g_active.move && std::strcmp(g_active.move->id, kPerfectParryId) == 0 && PlayerInWeskerMove(p) ? g_active.reached : -1.0f;
}

float KnifeRepairProgress() {
    const uintptr_t p = actors::InGame() ? actors::Player(0) : 0;
    return p && g_active.move == &kCombat[kKnifeRepairMove] && PlayerInWeskerMove(p) ? g_active.reached : -1.0f;
}
// whetstone.cpp: the repair's motion frame (1141_Sharpen's own frames: the converted sharpening keeps them), 0 until its motion runs, -1
// when it does not play.
float KnifeRepairFrame() {
    const uintptr_t p = actors::InGame() ? actors::Player(0) : 0;
    if (!p || g_active.move != &kCombat[kKnifeRepairMove] || !PlayerInWeskerMove(p)) return -1.0f;
    uint32_t motion = 0;
    float frame = 0.0f;
    if (!mem::Read(p + 0x384, motion) || (motion & 0xFFFF) != (g_active.motion & 0xFFFF) || !mem::Read(p + 0x398, frame)) return 0.0f;
    return frame;
}

// The knife repair's sharpening cut by the aim, a dodge or an attack (user, 2026-11-17: "it must be possible to interrupt the sharpening
// with an aim, a dodge, an attack"): as a parry's cut (CutMoveForParry) - player 1 back to free at once, the move's state dropped on the
// render thread (TickParryCut), the next move allowed from the carrier action meanwhile (StartCombatMove's afterCut). Whether the knife
// is repaired is knife_icon.cpp's (TickPendingRepair: only once the blade's rubbing is over).
bool CutKnifeRepair(const char* by) {
    const uintptr_t p = actors::InGame() ? actors::Player(0) : 0;
    if (!p || g_active.move != &kCombat[kKnifeRepairMove] || !PlayerInWeskerMove(p)) return false;
    const DWORD now = GetTickCount();
    LOG("wesker moves: the knife repair cut at %.0f %% by %s", g_active.reached * 100.0f, by ? by : "?");
    g_parryCutStart = g_active.start;
    g_parryCut = now ? now : 1;
    g_parryCutAsked = true;
    RequestPlayer(p, 0x00);
    return true;
}

bool TrainerMoveHidesWeapon() { return g_moveHidesWeapon.load(std::memory_order_relaxed); }

// swaps.cpp's "Vol d'arme (RE6) sur les ennemis armés": a Majini holding a weapon to strike with (the blades and blunt ones its archives
// mark wp_blds / wp_hand, the bottle included; not its guns, dynamite, fire or electric weapons, nor the big ones of the larger enemies).
bool MajiniHoldsStealable(uintptr_t target) {
    uintptr_t weapon = 0;
    const char* held = target && IsMajiniEnemy(target) && mem::Read(target + 0x1B6C, weapon) && weapon ? UnitClassName(weapon) : nullptr;
    if (!held) return false;
    for (const char* name : { "uWp50", "uWp51", "uWp52", "uWp53", "uWp55", "uWp57", "uWp59", "uWp5a", "uWp5f", "uWp62", "uWp69", "uWp6a",
                              "uWp6e", "uWp6f", "uWp71", "uWp72", "uWp73" })
        if (_stricmp(held, name) == 0) return true;
    return false;
}

bool PlayWeaponSteal(uintptr_t target) {
    if (!target) return false;
    // Without stamina (user, 2026-11-12: "the steal works with no stamina left: it is a melee attack, without stamina it must give the
    // kick without stamina"): RE6's blow without stamina on it.
    if (!StaminaAllows()) {
        LOG("wesker moves: no stamina, %s instead of the weapon steal on %08X", kCombat[kRe6Tired].name, static_cast<unsigned>(target));
        RequestCombatMove(kRe6Tired, target);
        return true;
    }
    // It costs as a free melee move (user, 2026-11-12: "the steals still use no stamina"; a move on a target skipped the spend), once it
    // starts (a request refused - a move still playing - costs nothing).
    RequestCombatMove(CombatIndex("melee.free_re6_common_weapon_steal"), target);
    g_moveRequestSpend = true;
    return true;
}

// RE9's axe counter on a Majini with one of RE9's axes in hand (ids 0x0118 / 0x0128 under "Haches de RE9..."), by the arm it attacks with:
// its hand nearer player 1 (joints 8 right, 13 left); -1 otherwise (the knife counter: the other enemies, the knives).
// `sheath`: the riposte of a parry from the sheath's aim - its axe (the parry comes before the sheath's weapon is drawn; the move draws it).
int AxeCounterMove(uintptr_t p, uintptr_t target, bool sheath = false) {
    const uint16_t item = !p ? 0 : sheath ? KnifeSlotItem(0) : PlayerHeldItem(p);
    if (!target || !NewWeaponAxes() || (item != 0x0118 && item != 0x0128) || !IsMajiniEnemy(target) || !PairSlotLoaded(140)) return -1;
    float me[3]{}, right[3]{}, left[3]{};
    if (!mem::SafeRead(reinterpret_cast<void*>(p + 0x30), me, sizeof(me)) || !JointWorldById(target, 8, right) ||
        !JointWorldById(target, 13, left))
        return -1;
    const bool leftArm = std::hypot(left[0] - me[0], left[2] - me[2]) < std::hypot(right[0] - me[0], right[2] - me[2]);
    // A long weapon (uWp59, read live on the user's countered Majini 2026-11-19): RE9's counter against them, its kick.
    uintptr_t weapon = 0;
    const char* held = mem::Read(target + 0x1B6C, weapon) && weapon ? UnitClassName(weapon) : nullptr;
    const bool longWeapon = held && std::strcmp(held, "uWp59") == 0 && PairSlotLoaded(136);
    LOG("wesker moves: RE9's axe counter on %08X holding %s, %s", static_cast<unsigned>(target), held ? held : "nothing",
        longWeapon ? "a long weapon" : leftArm ? "its left arm attacking" : "its right arm attacking");
    return CombatIndex(longWeapon ? "melee.free_re9_axe_parry_long" : leftArm ? "melee.free_re9_axe_parry_left" : "melee.free_re9_axe_parry_right");
}

// parry.cpp: the knife parry's riposte with RE9's axe on a Majini (user, 2026-11-19: "it does not work: I get a knife counter with the
// axe" - the knife parry, not the RE6 counter): RE9's axe counter by its attacking arm, chained as the perfect parry; false otherwise.
// action_log.cpp's enemy request hook (AxeHeldRefusesImpl above).
bool AxeHeldRefuses(uintptr_t e, int action) { return AxeHeldRefusesImpl(e, action); }

bool PlayAxeCounter(uintptr_t player, uintptr_t attacker) {
    // the sheath's aim's parry: the sheath's axe; the normal aim's (an inventory axe in hand): the one in hand (user, 2026-11-19: "the RE6
    // knife counter, the sheath's counters and the aim's counters, with the axe")
    const bool sheath = !ParryFromInventoryKnife();
    const int k = AxeCounterMove(player, attacker, sheath);
    if (k < 0) return false;
    g_axeCounterSheath = sheath;
    RequestCombatMove(k, attacker);
    g_moveRequestChained = true;
    return true;
}

bool PlayKnifeCounter(uintptr_t player, uintptr_t target) {
    if (!player || !target || !IsKnifeItem(PlayerHeldItem(player))) return false;
    if (const int axe = AxeCounterMove(player, target); axe >= 0) {
        g_axeCounterSheath = false;  // the axe in hand
        RequestCombatMove(axe, target);
        return true;
    }
    RequestCombatMove(CombatIndex("melee.free_re6_common_knife_counter"), target);
    return true;
}

bool PlayRe6Counter(int which, uintptr_t target) {
    if (which < 0 || which > 5 || !target) return false;
    const uintptr_t p = actors::InGame() ? actors::Player(0) : 0;
    // The knife in hand (user, 2026-11-10: "the knife counter replaces the RE6 counter if Chris has the knife in hand"; the knife aim lets
    // the RE6 parry through for it, parry.cpp TickRe6Input).
    if (p && IsKnifeItem(PlayerHeldItem(p))) {
        const int axe = AxeCounterMove(p, target);  // RE9's axe on a Majini, else the knife's
        g_axeCounterSheath = false;                  // the axe in hand
        RequestCombatMove(axe >= 0 ? axe : CombatIndex("melee.free_re6_common_knife_counter"), target);
        return true;
    }
    if (which == 5 && !(p && Re6WeaponTwoHanded(p))) which = 0;
    RequestCombatMove(kRe6Counters[which], target);
    return true;
}

// quick_knife.cpp: the RE6 melee takes the attack key's press (an enemy near or a crate in front, the option on for the played
// character): no quick shot, no shooting without aiming, no quick knife on it then.
bool Re6MeleeTakesFire() { return Re6MeleeWouldTake(actors::InGame() ? actors::Player(0) : 0); }
// player.cpp's inverted weapon motions: player 1's legs played from the trainer's own motions, made for his body already (user, 2026-11-30:
// "it raises the hips 10 cm in the diagonals too, which were fine as they were") - RE4 Remake's walk diagonals and crouch, RE6's ground.
bool Player1TrainerLegs() { return g_diagLayer7.load() != 0 || g_crouchWalk.load(std::memory_order_relaxed) || g_re6Ground != 0; }
// quick_knife.cpp: sprinting with a sprint attack chosen (the attack key's press is the sprint attack's, before the quick knife).
bool Re6SprintAttackTakesFire() { return actors::InGame() && Re6SprintAttackNow(); }

// swaps.cpp's per-character choices (kind 0 combo, 1 sprint attack, 2 elbow) and the reactions (kind 3: index 0-3).
void SetRe6MeleeChoice(int kind, int index, int value) {
    if (index < 0 || index >= kMaxSettingsRows) return;
    if (kind == 0) g_re6ComboOf[index] = value;
    else if (kind == 1) g_re6SprintOf[index] = value;
    else if (kind == 2) g_re6ElbowOf[index] = value;
    else if (kind == 3 && index < 4) g_re6MeleeState[index] = value;
    else if (kind == 4) g_re6SprintRandom[index] = value != 0;
    else if (kind == 5) g_re6ElbowRandom[index] = value != 0;
    else if (kind == 6) g_re6FinisherOf[index] = value;
}

// swaps.cpp: RE6's slide, the aim pressed during the sprint (see TickRe6Ground).
bool StartRe6Layered(int which, float startFrame, bool fromMove) {
    const uintptr_t p = actors::InGame() ? actors::Player(0) : 0;
    if (!p || g_re6Ground || (!fromMove && PlayerInWeskerMove(p))) return false;
    g_re6LayeredWhich = which;
    g_re6Ground = 3;
    g_re6SlideShot = false;  // RE6's slide pose until a shot
    g_re6GroundFrom = static_cast<uint16_t>(which);
    g_re6GroundSince = GetTickCount64();
    g_re6SlideFrame = startFrame;
    // The aim at once: from the sprint the game could take over a second (user: "one time in two the arms are aside until he is settled").
    uint32_t action = 0;
    if (mem::Read(p + 0x10E0, action) && !(action >= 0x1B && action <= 0x1E)) RequestPlayer(p, 0x1B);
    return true;
}

// An item the game does not aim (an ammunition box, herbs, a spray: user, 2026-11-09, "the slide bugs with an ammunition box in hand"): the
// aim never starts, so the slide under the aim stopped after 400 ms while the game ran on; the whole-body slide (its own pose) instead,
// down at its end with the aim held (Re6EvadeEnded).
bool StartRe6AimSlide() {
    const uintptr_t p = actors::InGame() ? actors::Player(0) : 0;
    if (p && Re6HeldPoseSlot(p) == 30) {
        const bool started = StartCombatMove(CombatIndex("melee.free_re6_slide"), 0, true);
        LOG("re6 slide: an item in hand, the whole-body slide %s", started ? "started" : "failed");
        return started;
    }
    return StartRe6Layered(4, 0.0f, false);
}

// quick_knife.cpp: the RE6 quick shot with a knife in hand plays RE6's knife dash on its target (0: straight ahead, the nearest within 3 m
// locked as any move); its stamina is the quick shot's (paid there). `back`: its backward version (a direction held away from the target).
bool StartKnifeQuickShot(uintptr_t target, bool back) {
    const int k = CombatIndex(back ? "melee.free_re6_chris_knife_quick_shot_back" : "melee.free_re6_chris_knife_quick_shot");
    return k >= 0 && StartCombatMove(k, target, target == 0);
}

bool StartDodgeMove(const char* id) {
    for (int k = 0; k < static_cast<int>(std::size(kCombat)); ++k)
        if (std::strcmp(kCombat[k].id, id) == 0) return StartCombatMove(k);
    LOG("wesker moves: no move %s", id);
    return false;
}

// perfect_dodge.cpp: one of RE3 remake's dodges plays (its aim window starts at its end).
bool Re3DodgePlaying() { return g_re3DodgePlaying.load(); }

// perfect_dodge.cpp: RE3's perfect dodge played over the dodge in progress (a trainer move or the game's).
bool StartChainedMove(const char* id) {
    const int k = CombatIndex(id);
    return k >= 0 && StartCombatMove(k, 0, true);
}

// swaps.cpp's dodge while aiming from the frozen duck (user, 2026-11-09: "from the frozen pose, the dives on the other key, since I am
// aiming"): the duck left for the dodge (nullptr: only left, for the game's own dodge); the dodge in place goes on from the duck's frame,
// its rest standing him up.
bool Re6Ducked() { return g_re6Ground == 2; }

// swaps.cpp: "Glissade (RE6) : réaction d'un Majini normal / déjà sonné".
void SetSlideState(bool staggered, int state) { g_slideState[staggered ? 1 : 0] = state; }

bool StartDodgeFromDuck(const char* id) {
    const uintptr_t p = actors::InGame() ? actors::Player(0) : 0;
    if (!p || g_re6Ground != 2) return false;
    g_re6Ground = 0;
    Re6GroundLegsOff(p);
    if (!id) return true;
    if (std::strcmp(id, "melee.free_re6_dodge_duck") == 0) g_moveBeginOverride = 16.0f;  // re6_evade.lmt 46 = BhB 38's frame 16
    const bool started = StartDodgeMove(id);
    g_moveBeginOverride = -1.0f;
    LOG("re6 crouch: %s from the duck %s", id, started ? "started" : "failed");
    return started;
}

// parry.cpp: Jill knocked down by a parry's reaction (user, 2026-10-26: "Au sol" teleported her standing).
void MarkJillFallen(uintptr_t jill) {
    const DWORD tick = GetTickCount();
    g_jillKnockedTick = tick ? tick : 1;
    g_jillKnocked = jill;
}

// action_log.cpp's enemy request hook: the Executioner in Jill's throw (false = refused, `action` may be replaced).
// Jill out of a fall of the trainer's (a move, a parry's reaction): her AI's request (not a damage, a death, her getup
// or a hold) becomes her getup. Her Sleep put there instead with her device under the threshold did not hold (2026-10-26,
// logged: Sleep, then 9 ms later her getup again): her AI's request RVA 0x5D0D90 (vfunc +0x48 of her AI at Jill+0x1B68,
// vtable RVA 0xB98680) sets its own timer for the action it asks (+0x30), so it still waited for its getup. Only her
// native throw keeps her down (the parries throw her, parry.cpp).
void JillGetupRequest(uintptr_t enemy, int* action) {
    if (!enemy || enemy != g_jillKnocked.load(std::memory_order_relaxed)) return;
    if (static_cast<int32_t>(GetTickCount() - g_jillKnockedTick.load()) > 8000) {
        g_jillKnocked = 0;
        return;
    }
    uint32_t current = 0;
    if (!mem::Read(enemy + 0x10E0, current)) return;
    const char* now = ActionTail(enemy, current);
    const char* asked = ActionTail(enemy, static_cast<uint32_t>(*action));
    if (std::strstr(now, "Getup") || std::strstr(now, "Sleep") || std::strstr(asked, "Getup") || std::strstr(asked, "Die") ||
        std::strstr(asked, "Caught") || std::strstr(asked, "Sleep")) {
        g_jillKnocked = 0;
        return;
    }
    const bool fallen = std::strstr(now, "KnockDown") || std::strstr(now, "DmgBlow");
    if (!fallen || std::strstr(asked, "Dmg")) return;
    const int getup = JillAction(enemy, "DmgGetup");
    if (getup < 0) return;
    LOG("wesker moves: Jill %08X after %s: her AI's %s (%X) -> her getup %X", static_cast<unsigned>(enemy), now, asked, *action,
        getup);
    *action = getup;
    g_jillKnocked = 0;
}

bool EscapeCooldown(uintptr_t enemy) {
    return enemy && enemy == g_escapeCooldownUnit.load(std::memory_order_relaxed) &&
           static_cast<int32_t>(GetTickCount() - g_escapeCooldownSince.load()) < static_cast<int32_t>(kEscapeCooldownMs);
}

bool WeskerPuppetRequest(uintptr_t enemy, int* action) {
    // A straight blow-off's landing (user, 2026-11-10: "it lands on its back but gets up on its belly"): the game picks its lying and dead
    // states for the flight it chose, not the one played (0x52A / 0x52B): they follow the body as it lies (its hips under 60 cm, the
    // pelvis's front up or down).
    if (enemy && enemy == g_straightBlowUnit.load(std::memory_order_relaxed) &&
        static_cast<int32_t>(GetTickCount() - g_straightBlowTick.load()) < 8000 &&
        (*action == 0x6A || *action == 0x6B || *action == 0x8D || *action == 0x8E)) {
        float hip = 0.0f, facing = 0.0f;
        LyingOnBack(enemy, &hip, &facing);
        if (hip > 0.0f && hip < 60.0f && facing != 0.0f) {
            const bool down = facing < 0.0f;
            const int want = *action == 0x6A || *action == 0x6B ? (down ? 0x6B : 0x6A) : (down ? 0x8E : 0x8D);
            LOG("wesker moves: %08X lands from its straight blow-off on its %s (hips %.0f cm): %X%s", static_cast<unsigned>(enemy),
                down ? "belly" : "back", hip, want, want != *action ? " in place of the game's" : "");
            *action = want;
        }
    }
    // A pair's Majini plays its side to its end (user, 2026-11-10, Jake's Ground and Sherry's Head Flash: a survivor "teleports standing";
    // logged: its AI's AtkInst 0x16 a tenth of a second after the blow took it out of BackHoldDmg): its requests refused meanwhile but
    // its lying and dead ones (RiseFaceDown / Up 0x6B / 0x6A, Dead 0x6C, DeadFaceUp / Down 0x8D / 0x8E) and the pair's BackHoldDmg.
    const bool standing = enemy && enemy == g_standingPair.load(std::memory_order_relaxed);  // ends standing: no lying action meanwhile
    // Never its head's loss (user, 2026-11-12: refused, a Majini fought on headless - the game had blown the head already):
    // DmgAppearPlaga 0x84 / 0x85, DeadHeadExplosion 0x95.
    const bool fatal = *action == 0x84 || *action == 0x85 || *action == 0x95;
    if (enemy && enemy == g_pairLock.unit && IsMajiniEnemy(enemy) && *action != 0x9C && !fatal &&
        (standing || (*action != 0x6A && *action != 0x6B && *action != 0x6C && *action != 0x8D && *action != 0x8E))) {
        static uintptr_t told = 0;
        if (told != enemy) {
            told = enemy;
            LOG("wesker moves: %08X asked %X during its pair's side: refused", static_cast<unsigned>(enemy), *action);
        }
        return false;
    }
    if (enemy && enemy == g_jill2Survivor.load(std::memory_order_relaxed)) {
        if (static_cast<int32_t>(GetTickCount() - g_jill2SurvivorSince.load()) > 5000) {
            g_jill2Survivor = 0;
        } else if (*action == 0x6B) {
            const int wait = PlayerActionNamed(enemy, "cEm10ActWait");
            g_jill2Survivor = 0;
            if (wait >= 0) {
                LOG("wesker moves: the RiseFaceDown after Jill's second throw (up already) -> its Wait %X", wait);
                *action = wait;
            }
        }
    }
    if (enemy && enemy == g_neckMajini.load(std::memory_order_relaxed)) {
        if (static_cast<int32_t>(GetTickCount() - g_neckMajiniSince.load()) > 10000) {
            g_neckMajini = 0;
        } else if (*action == 0x6B) {
            const int wait = PlayerActionNamed(enemy, "cEm10ActWait");
            g_neckMajini = 0;
            if (wait >= 0) {
                LOG("back grab: the Majini's RiseFaceDown after the neck break -> its Wait %X", wait);
                *action = wait;
            }
        }
    }
    JillGetupRequest(enemy, action);
    return PuppetRequest(enemy, action);
}

// The guard riposte of the parry (parry.cpp, "Garde de Wesker"): player 1 invulnerable the whole guard (user,
// 2026-10-23: another enemy hit him while he was still in it), from the parry until his guard motion em80 0x74 ends.
std::atomic<DWORD> g_guardTick{ 0 };

bool GuardRiposteActive(uintptr_t player) {
    const DWORD since = g_guardTick.load(std::memory_order_relaxed);
    if (!since) return false;
    if (static_cast<int32_t>(GetTickCount() - since) < 600) return true;  // its motion not started yet
    uint32_t motion = 0;
    if (PlayerInWeskerMove(player) && mem::Read(player + 0x384, motion) && (motion & 0xFFFF) == g_riposteMotion.load())
        return true;
    g_guardTick = 0;
    return false;
}

void ForceNextEnemyMotion(uintptr_t enemy, uint32_t motion) {
    EnsureSetMotionHook();
    const DWORD now = GetTickCount();
    g_forcedMotionStart = 0.0f;
    g_forcedMotionBlend = 0.0f;
    g_forcedMotion = motion;
    g_forcedMotionTick = now ? now : 1;
    g_forcedMotionUnit = enemy;
}

// The next motion from a frame, cross-faded over a blend (frames).
void ForceNextEnemyMotionFrom(uintptr_t enemy, uint32_t motion, float start, float blend) {
    ForceNextEnemyMotion(enemy, motion);
    g_forcedMotionBlend = blend;
    g_forcedMotionStart = start;
}

// A Majini rising from its knees (user, 2026-11-19, RE9's axe counter let go: "not the one where it holds its leg: the one where its knees
// really touch the ground, and only its rising part, not the whole loop on the ground"): the leg shot's kneel, DmgLeg 0x70 playing motion
// 0x520 (recorded on two Majini shot in the leg that day: down on a knee, its other thigh 48 cm high, until frame ~62, up by 140 of 180,
// then its Wait), from kKneelRiseFrame cross-faded from its RE9 pose; the kneeling state 18 (a leg hit's part kind 7, no light hit) so the
// prompt its motion opens while it rises is the Finisher, not its Leg Front (user, 2026-11-19: "keep the finisher during the rise too, only
// after an axe counter"); the trainer's own Finisher prompt on it until it stands (g_axeHeld, rising: TickDropPrompt).
bool RiseFromKnees(uintptr_t e) {
    int16_t health = 0;
    if (!e || !IsMajiniEnemy(e) || !mem::Read(e + 0x1364, health) || health <= 0) return false;
    int i = AxeFinisherIndex(e);
    for (int k = 0; i < 0 && k < static_cast<int>(std::size(g_axeHeld)); ++k)
        if (!g_axeHeld[k].unit.load()) i = k;
    if (i >= 0) {
        g_axeHeld[i].rising = true;  // before its request: no longer refused (AxeHeldRefuses)
        g_axeHeld[i].tick = GetTickCount() | 1;
        g_axeHeld[i].unit = e;
    }
    ForceNextEnemyMotionFrom(e, kKneelRiseMotion, kKneelRiseFrame, kKneelRiseBlend);
    g_kneelWatch = e;  // research: its motions after it (TickKneelWatch)
    g_kneelWatchTick = GetTickCount() | 1;
    const bool asked = ForceMajiniState(e, 18);
    if (!asked) DropAxeHeld(e);
    return asked;
}
bool FinisherKnifeOnly() { return g_finisherKnifeOnly.load(std::memory_order_relaxed); }

// movement.cpp ("Marcher pendant les actions"): player 1 walks during the parry's guard.
bool WeskerGuardPlaying() {
    const uintptr_t p = actors::InGame() ? actors::Player(0) : 0;
    return p && g_riposteMotion.load() == ((static_cast<uint32_t>(kWeskerBank) << 8) | 0x74) && PlayerInWeskerMove(p) &&
           GuardRiposteActive(p);
}

// movement.cpp: the leg walk's layer speed during the guard, against its time scale (user: the guard faster, not the
// walk).
float WeskerGuardLegSpeed() {
    const float factor = g_guardSpeed.load(std::memory_order_relaxed);
    return g_guardSped && factor > 0.01f ? 1.0f / factor : 1.0f;
}

bool PlayRiposte(int named, uint32_t motion) {
    EnsureGrabRefusalHook();
    const DWORD now = GetTickCount();
    g_riposteMotion = motion;
    g_guardTick = now ? now : 1;
    if (PlayNamedMove(named)) return true;
    g_guardTick = 0;
    return false;
}

bool PlayGuardRiposte() {
    g_counterTarget = 0;
    return PlayRiposte(0, (static_cast<uint32_t>(kWeskerBank) << 8) | 0x74);
}

// forced_death.cpp: the enemy of Jill's throw it has no throw for, 0 once 5 s old.
uintptr_t WeskerThrowOther() {
    const DWORD tick = g_throwOtherTick.load(std::memory_order_relaxed);
    return tick && static_cast<int32_t>(GetTickCount() - tick) < 5000 ? g_throwOther.load(std::memory_order_relaxed) : 0;
}

// rocket_catch.cpp: Wesker's rocket catch on player 1, invulnerable through it as through the guard.
bool PlayRocketCatch() {
    g_counterTarget = 0;
    return PlayRiposte(9, (static_cast<uint32_t>(kWeskerBank) << 8) | 0xD7);
}

// rocket_catch.cpp: the blast of a rocket sent back, as strong as player 1's own (user, 2026-10-25: the enemy rocket's
// blast hurts the Majini "far less than a rocket of Chris", its shooter not at all): every enemy whose body is within
// `radius` takes `damage` and is blown off, the kill credited to player 1 (Strike, as Wesker's blows).
bool RequestOwnDeath(uintptr_t unit);  // forced_death.cpp: its own death action

int RocketBlast(const float* at, float radius, int damage) {
    const uintptr_t p = actors::InGame() ? actors::Player(0) : 0;
    if (!p) return 0;
    const CombatMove blast{ "rocket_blast", "roquette renvoyée", 0, 0, damage, Reaction::BlowOff, 1.0f, 0.0f };
    int hit = 0;
    for (uintptr_t e : actors::Enemies()) {
        float pos[3]{};
        if (!mem::SafeRead(reinterpret_cast<void*>(e + 0x30), pos, sizeof(pos))) continue;
        const float height = std::clamp(at[1] - pos[1], 50.0f, 200.0f);  // the nearest point of its body
        const float dx = at[0] - pos[0], dy = at[1] - (pos[1] + height), dz = at[2] - pos[2];
        if (dx * dx + dy * dy + dz * dz > radius * radius) continue;
        // An enemy it has no reaction for (the RPG Majini, logged 2026-10-25: "no reaction", left at 0 health) plays its
        // own death.
        int16_t health = 0;
        if (!Strike(p, e, blast) && mem::Read(e + 0x1364, health) && health <= 0) RequestOwnDeath(e);
        ++hit;
    }
    return hit;
}

// `variant`: 0 Chris's counter, 1 Sheva's (kCounters).
bool PlayCounterRiposte(uintptr_t target, int variant) {
    // A leaping enemy (dogs, lickers, spider and flying parasites): RE6's counter against them (user, 2026-11-15), its two-handed one with a
    // two-handed weapon.
    if (target && LeapEnemy(target)) {
        const uintptr_t p = actors::InGame() ? actors::Player(0) : 0;
        const int counter = p && Re6WeaponTwoHanded(p) ? kRe6CounterLongMove : kRe6CounterMove;
        const bool started = StartCombatMove(counter, target, true);
        LOG("wesker moves: the RE6 parry's counter on the leaping %s %08X: %s instead %s", UnitClassName(target), static_cast<unsigned>(target),
            kCombat[counter].name, started ? "started" : "refused");
        if (started) return true;
    }
    if (target) EnsurePlayerContactHook();
    g_counterTarget = target;
    g_counterPunchDue = target != 0;
    g_counterSwung = false;
    g_counterVariant = variant == 1 ? 1 : 0;
    return PlayRiposte(variant == 1 ? 10 : 1, CounterMotion(variant));
}

// "Chris Contre RE6" / "Sheva Contre RE6" (user, 2026-11-01: "the counters the RE6 parries use in the free melee, tunable
// like Josh's counter: power, critical..."): the counter played on the nearest enemy (3 m), turned to it, without a
// parry; its blow is the parry's (parry.cpp CounterPunchLands), tuned by the line of the counter playing.
const char* CounterTuningId() { return kCounterIds[g_counterVariant.load(std::memory_order_relaxed) == 1 ? 1 : 0]; }

bool PlayFreeCounter(int variant) {
    if (!StaminaAllows()) return false;
    const uintptr_t p = FreePlayer1();
    if (!p || !PrepareWeskerMoves()) return false;
    float at[3]{};
    const uintptr_t target = NearestEnemy(p, 300.0f, at);
    if (target) FacePlayerTowards(p, at);
    if (!PlayCounterRiposte(target, variant)) return false;
    StaminaSpendRe6Counter();
    LOG("wesker moves: %s's counter (free melee) on %08X", variant == 1 ? "Sheva" : "Chris", static_cast<unsigned>(target));
    return true;
}

// parry.cpp: the table's reaction for the counter's blow, as Strike gives it to the trainer's moves.
bool TrainerMoveReact(uintptr_t p, uintptr_t enemy, int reaction) { return ReactInPlace(p, enemy, reaction, true); }

// player.cpp (hit reaction, SubHealth), quick_knife.cpp (blood) and grabs.cpp: player 1 is in one of these attacks or
// in the parry's guard.
bool WeskerMoveInvulnerable(uintptr_t player) {
    if (!player || player != actors::Player(0)) return false;
    return g_invulnerable.load(std::memory_order_relaxed) || GuardRiposteActive(player) ||
           g_neckKiller.load(std::memory_order_relaxed);  // the back grab's neck break (no other grab, no hit)
}

// player.cpp's voice hook: no voice line from either player while a borrowed boss move starts (g_bossMoveStart).
bool BossMoveSilencesVoices() {
    const DWORD start = g_bossMoveStart.load(std::memory_order_relaxed);
    return start && static_cast<int32_t>(GetTickCount() - start) < 2500;
}

namespace {
// Chris shaking his right hand after a punch (user, 2026-10-24: after the RE6 parry's counter and his punch 0x37, "as if
// he had hurt himself"): the move ends before it, player 1 asked back to idle (RequestAction 0x00) at the frame the
// shake starts. Measured on the motions (bones 6 / 8, the right forearm and hand, fast and reversing while the body is
// still; scratchpad shake.py): pl00action 0x0C (action 0x37, 131 frames, the punch at frame 28) shakes from frame ~82,
// em80_pl 0x01 (the counter, 176 frames, the punch at 66) from ~108. Arm Front 0x10A and the finisher 0x10F do not.
struct HandShakeCut {
    uint32_t motion;
    float frame;
    bool chrisOnly;  // a motion of Chris's own list (another character's 0x10C is another move)
};
constexpr HandShakeCut kHandShakeCuts[] = {
    { 0x10C, 80.0f, true },
    { (static_cast<uint32_t>(kWeskerPlayerBank) << 8) | 0x01, 106.0f, false },
};
uint32_t g_shakeCut = 0;  // render thread: the motion already cut, asked once

bool MeleeOrCarrier(uint32_t action) {
    return (action >= 0x30 && action <= 0x4D) || action == 0x6F || action == 0xAC || action == 0xAD || action == kCarrier;
}

void TickHandShakeCut() {
    const uintptr_t p = actors::InGame() ? actors::Player(0) : 0;
    uint32_t motion = 0, action = 0;
    float frame = 0;
    if (!p || !mem::Read(p + 0x384, motion) || !mem::Read(p + 0x10E0, action) || !mem::Read(p + 0x398, frame) ||
        !MeleeOrCarrier(action)) {
        g_shakeCut = 0;
        return;
    }
    motion &= 0xFFFF;
    const HandShakeCut* cut = nullptr;
    for (const HandShakeCut& c : kHandShakeCuts)
        if (c.motion == motion) cut = &c;
    if (!cut || frame < cut->frame) {
        g_shakeCut = 0;
        return;
    }
    if (g_shakeCut == motion) return;
    if (cut->chrisOnly) {
        uintptr_t profile = 0;
        uint32_t character = 0xFF;
        if (!mem::Read(reinterpret_cast<uintptr_t>(mem::Rva(0xDB2158)), profile) || !profile ||
            !mem::Read(profile + 0x23318, character) || character != 0)
            return;
    }
    g_shakeCut = motion;
    const bool asked = RequestPlayer(p, 0x00);
    LOG("hand shake cut: motion %X (action %X) at frame %.0f, idle %s", motion, action, frame, asked ? "asked" : "failed");
}
}  // namespace

// time_speed.cpp ("Vitesse du corps à corps"): player 1 in a melee attack: the game's melee moves (0x30-0x4D, 0x6F, the
// Reunion 0xAC / 0xAD), the trainer's strikes and throw (the carrier 0x81 with a damaging move), the RE6 parry's
// counter and the grab escapes (user, 2026-10-24: "the escapes too"; in the event action 0x80000000, motion bank F =
// the grabber's list: Majini back / front 0xF68 / 0xF6F, female 0xFA4 / 0xFAB, MODLOG grabs; the licker's throw-off
// 0xF2F, licker.cpp) and the parries' ripostes (user, 2026-10-24: the knife slash 0x3E, Wesker's guard and the RE6
// counter, GuardRiposteActive; Jill's throw is a carrier move); not the dodges.
// stamina.cpp: a dodge of the trainer's playing (its getups and the duck's pieces too), RE6's slide or a dive under the aim (the refill held).
bool Player1InTrainerDodge() {
    const uintptr_t p = actors::InGame() ? actors::Player(0) : 0;
    uint32_t action = 0;
    if (!p) return false;
    if (g_re6Ground == 3) return true;
    return mem::Read(p + 0x10E0, action) && action == kCarrier && g_active.move && g_active.move->damage == 0;
}

bool Player1InMeleeAttack() {
    const uintptr_t p = actors::InGame() ? actors::Player(0) : 0;
    uint32_t action = 0;
    if (!p || !mem::Read(p + 0x10E0, action)) return false;
    if ((action >= 0x30 && action <= 0x4D) || action == 0x6F || action == 0xAC || action == 0xAD) return true;
    if (action == 0x80000000) {
        uint32_t motion = 0;
        if (!mem::Read(p + 0x384, motion)) return false;
        motion &= 0xFFFF;
        return motion == 0xF68 || motion == 0xF6F || motion == 0xFA4 || motion == 0xFAB || motion == 0xF2F;
    }
    if (action != kCarrier) return false;
    if ((g_active.move && g_active.move->damage > 0) || GuardRiposteActive(p)) return true;
    uint32_t motion = 0;
    return mem::Read(p + 0x384, motion) && ((motion & 0xFFFF) == CounterMotion(0) || (motion & 0xFFFF) == CounterMotion(1));
}

// Jill's throw (a carrier move): the Majini or Jill in it, sped up with player 1 ("Vitesse du corps à corps"); the
// game's synchronised moves are found by their start (time_speed.cpp). 0 otherwise.
uintptr_t Player1SyncedMeleeTarget() {
    const uintptr_t p = actors::InGame() ? actors::Player(0) : 0;
    uint32_t action = 0;
    if (!p || !mem::Read(p + 0x10E0, action)) return 0;
    if (action == kCarrier && g_active.move && g_active.move->reaction == Reaction::Thrown)
        return g_thrownUnit.load() ? g_thrownUnit.load() : g_caught;
    return 0;
}

// A duo move's sub-tab: its character's (melee.free_<who>_tag_...).
const char* TagCategory(const char* id) {
    static constexpr struct { const char* key; const char* category; } kTabs[] = {
        { "melee.free_chris_", "Mêlée libre Chris" },     { "melee.free_wesker_", "Mêlée libre Wesker" },
        { "melee.free_sheva_", "Mêlée libre Sheva" },     { "melee.free_josh_", "Mêlée libre Josh" },
        { "melee.free_excella_", "Mêlée libre Excella" }, { "melee.free_barry_", "Mêlée libre Barry" },
        { "melee.free_rebecca_", "Mêlée libre Rebecca" },
    };
    for (const auto& tab : kTabs)
        if (std::strncmp(id, tab.key, std::strlen(tab.key)) == 0) return tab.category;
    return "Mêlée libre";
}

// "Test : corps à corps de RE6": its line of DataDir\motions\re6_melee.txt (index, source list and slot, frames, side, forward,
// attack@frame).
const std::vector<std::string>& Re6MeleeRows() {
    static std::vector<std::string> rows;
    if (rows.empty()) {
        std::ifstream f(logx::DataDir() + L"\\motions\\re6_melee.txt");
        std::string line;
        std::getline(f, line);  // its header
        while (std::getline(f, line)) rows.push_back(line);
    }
    return rows;
}

std::string Re6MeleeLabel(int index) {
    const std::vector<std::string>& rows = Re6MeleeRows();
    if (index < 0 || index >= static_cast<int>(rows.size())) return "?";
    std::string cells[6];
    size_t from = 0;
    for (int c = 0; c < 6; ++c) {
        const size_t tab = rows[index].find('\t', from);
        cells[c] = rows[index].substr(from, tab == std::string::npos ? std::string::npos : tab - from);
        if (tab == std::string::npos) break;
        from = tab + 1;
    }
    return cells[1] + ", " + cells[2] + " images, avance " + cells[4] + " cm, attaque " + cells[5];
}

// The tests of Leon's RE9 / RE4 remake animations (user, 2026-11-27: "three test sliders: RE9's kicks - I tell you which are the head and
// the legs -, the same for RE4, one for RE9's animations - which are the quick shots, the close-range ones, the draws"): each slider picks a
// motion of re9_leon_moves.lmt (numbered from 1 in its group); its action, or the slider moved and left still 0.4 s, plays it on Chris in
// place (no hit), its number and its RE9 / RE4 remake name in a toast (DataDir motions re9_leon_moves.txt: index, name, frames).
struct Re9Test {
    const char* id;
    const char* name;
    const char* help;
    int first, count;
};
constexpr Re9Test kRe9Tests[] = {
    { "test.re9_kicks", "Test : coups de pied de Leon (RE9)",
      "Joue sur Chris, sur place, le coup de Leon de Resident Evil Requiem choisi par le curseur (1 à 17 : ses coups de pied, son coude, "
      "son crochet, son pas en avant), avec son numéro et son nom. Dis-moi lesquels sortent sur un ennemi étourdi à la tête et lesquels "
      "sur un ennemi étourdi aux jambes.",
      0, 17 },
    { "test.re4r_kicks", "Test : coups de pied de Leon (RE4 Remake)",
      "Joue sur Chris, sur place, le coup de pied de Leon de Resident Evil 4 Remake choisi par le curseur (1 à 8 : ses coups après un "
      "étourdissement), avec son numéro et son nom. Dis-moi lesquels sortent sur un ennemi étourdi à la tête et lesquels aux jambes.",
      17, 8 },
    { "test.re9_gun_anims", "Test : animations d'armes de Leon (RE9)",
      "Joue sur Chris, sur place, l'animation du pistolet de Leon de Resident Evil Requiem choisie par le curseur (1 à 41 : visées, tirs, "
      "dégainer, rengainer, reprise en main, tirs en courant et leurs variantes), avec son numéro et son nom. Prends un pistolet en main. "
      "Dis-moi lesquelles sont les quick shots, la visée de près (combat rapproché, contre un mur) et le dégainer après une lutte.",
      25, 41 },
    // Ada's (user, 2026-12-01: "you cannot wire Ada's blows yet: as for Leon, I tell you first which come out on a leg stagger and which on
    // a head stagger - prepare the test"): research/re4r_anims/poc/re4r_ada_moves.lmt appended to re9_leon_moves.lmt as 66-80 (cha8 =
    // Ada played in Separate Ways: 0800 attack_upper, 0900-0908 fatal, general2 0500 / 0501 attack_fine, 0530 / 0531 attack_lower, Ability
    // 020 BrutalKill).
    { "test.re4r_ada_kicks", "Test : coups d'Ada (RE4 Remake)",
      "Joue sur le joueur 1, sur place, le coup d'Ada de Resident Evil 4 Remake choisi par le curseur (1 à 15 : son coup vers le haut, ses "
      "coups après un étourdissement, ses attaques au couteau, ses attaques basses, son Brutal Kill), avec son numéro et son nom. Dis-moi "
      "lesquels sortent sur un ennemi étourdi à la tête et lesquels aux jambes.",
      66, 15 },
};
const std::vector<std::string>& Re9TestNames() {
    static std::vector<std::string> names;
    static bool loaded = false;
    if (loaded) return names;
    loaded = true;
    std::ifstream f(logx::DataDir() + L"\\motions\\re9_leon_moves.txt");
    std::string line;
    while (std::getline(f, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const size_t a = line.find('\t');
        const size_t b = a == std::string::npos ? std::string::npos : line.find('\t', a + 1);
        if (b == std::string::npos) continue;
        std::string name = line.substr(a + 1, b - a - 1);
        for (const char* prefix : { "ch0100_", "cha0_", "cha8_" })
            if (name.rfind(prefix, 0) == 0) name = name.substr(std::strlen(prefix));
        names.push_back(name + " (" + line.substr(b + 1) + " images)");
    }
    return names;
}
bool PlayRe9Test(const Re9Test& test) {
    Feature* const f = Find(test.id);
    if (!f) return false;
    const int n = std::clamp(static_cast<int>(std::lround(f->value)), 1, test.count);
    const int index = test.first + n - 1;
    const auto& names = Re9TestNames();
    const std::string name = index < static_cast<int>(names.size()) ? names[index] : std::string("?");
    if (Player1MovePlaying()) {
        Toast(std::string(test.name) + " " + std::to_string(n) + i18n::Tr(" : un mouvement est déjà en cours"), false);
        return false;
    }
    if (!Re9MotionCount()) {
        Toast(i18n::Tr("re9_leon_moves.lmt manquant dans le dossier motions"), false);
        return false;
    }
    g_re9TestIndex = index;
    LOG("wesker moves: RE9 test %s %d -> re9_leon_moves.lmt %d %s", test.id, n, index, name.c_str());
    Toast(std::to_string(n) + " / " + std::to_string(test.count) + " : " + name, true);
    RequestCombatMove(kRe9TestMove, 0);
    return true;
}
// A slider moved and left still 0.4 s: its motion played (in game, the overlay open or not).
void TickRe9Tests() {
    static float seen[std::size(kRe9Tests)] = {};
    static DWORD movedAt[std::size(kRe9Tests)] = {};
    static bool started = false;
    const DWORD now = GetTickCount();
    for (size_t i = 0; i < std::size(kRe9Tests); ++i) {
        Feature* const f = Find(kRe9Tests[i].id);
        if (!f) continue;
        if (!started) {
            seen[i] = f->value;
            continue;
        }
        if (f->value != seen[i]) {
            seen[i] = f->value;
            movedAt[i] = now ? now : 1;
        } else if (movedAt[i] && now - movedAt[i] >= 400) {
            movedAt[i] = 0;
            if (actors::InGame()) PlayRe9Test(kRe9Tests[i]);
        }
    }
    started = true;
}

void RegisterWeskerMoves() {
    for (const Re9Test& test : kRe9Tests)
        Add({ .id = test.id, .name = test.name, .help = test.help, .category = "Diagnostic", .kind = Kind::Action,
              .run = [&test] { return PlayRe9Test(test); },
              .available = [] { return actors::InGame(); },
              .value = 1.0f, .valueMin = 1.0f, .valueMax = static_cast<float>(test.count), .valueFormat = "%.0f", .valueStep = 1.0f });
    OnFrame(TickRe9Tests);
    Add({ .id = "test.env_scan", .name = "Tester la détection du décor (exécutions RE6)",
          .help = "Écrit dans trainer.log les murs et obstacles bas trouvés autour du joueur 1 (3 m), avec la hauteur de leur dessus.",
          .category = "Diagnostic", .kind = Kind::Action,
          .run = [] {
              if (!EnsurePadQueryHooks()) return false;  // the scan runs on the game thread
              g_envScanAsked = true;
              return true;
          },
          .available = [] { return actors::InGame(); } });
    constexpr int kRe6TestMove = CombatIndex("melee.re6_melee_test_move");
    static_assert(kRe6TestMove >= 0);
    // Each kick group's "_1" line (at the table's end) listed right after its row (user, 2026-12-01).
    std::vector<int> order;
    for (int k = 0; k < static_cast<int>(std::size(kCombat)); ++k) {
        const size_t len = std::strlen(kCombat[k].id);
        if (len > 2 && std::strcmp(kCombat[k].id + len - 2, "_1") == 0 && KickGroupVariant(kCombat[k].id)) continue;
        order.push_back(k);
        for (const char* r : kKickGroups) {
            if (std::strcmp(kCombat[k].id, r) != 0) continue;
            const std::string first = std::string(r) + "_1";
            for (int j = 0; j < static_cast<int>(std::size(kCombat)); ++j)
                if (first == kCombat[j].id) order.push_back(j);
        }
    }
    for (const int k : order) {
        if (k == kThrow2Catch || k == kRe6TestMove || k == kRe6JakeGroundBelly) continue;  // started by the leap / the test / his Ground
        // Leon's three knife slashes out of his tab (user, 2026-11-12: once his slash is on the alternative knife), his back escape too.
        if (std::strncmp(kCombat[k].id, "melee.free_leon_slash", 21) == 0 || std::strcmp(kCombat[k].id, "melee.free_leon_escape_back") == 0) continue;
        if (k == kKnifeRepairMove) continue;  // the knife repair's animation (knife_icon.cpp)
        if (std::strcmp(kCombat[k].id, "melee.free_dog_release_kick") == 0) continue;  // the dog escape's end only
        if (std::strncmp(kCombat[k].id, "melee.ndesu_grab_", 17) == 0) continue;  // the Ndesu's grab (ndesu_foot.cpp) only
        if (std::strncmp(kCombat[k].id, "melee.ndesu_climb_", 18) == 0) continue;  // the climb on the Ndesu (ndesu_foot.cpp) only
        if (std::strncmp(kCombat[k].id, "melee.free_re9_wall_", 20) == 0) continue;  // one row for them all (kRe9WallRow, below)
        // The tests' move; Chris's mixes' lines (each one a move with a row of its own: its row draws them). The other groups' lines are
        // rows of their own (user, 2026-12-01: chosen one by one, each with its own settings).
        if (k == kRe9TestMove || (KickGroupVariant(kCombat[k].id) && std::strncmp(kCombat[k].id, "melee.free_chris_mix_", 21) == 0)) continue;
        if (std::strncmp(kCombat[k].id, "melee.free_re9_axe_parry_", 25) == 0) continue;  // the axe counters: one row ("melee.free_re9_axe_parry")
        if (AxeVariantId(kCombat[k].id)) continue;  // the axe finishers' / escapes' / Grounds' variants: their group's row
        if (std::strncmp(kCombat[k].id, "melee.free_leon_dodge_wall_run_", 31) == 0) continue;  // the wall run's distances (LeonWallRunMove)
        if (std::strncmp(kCombat[k].id, "melee.free_leon_r_decap_down", 28) == 0 || std::strncmp(kCombat[k].id, "melee.free_leon_r_decap_up", 26) == 0)
            continue;  // the knife Ground's eight: one row ("melee.free_leon_r_decap_ground")
        // Its sub-tab's "Dodge" (below): free while a move plays; the attacks wait for its end.
        const bool dodge = IsDodgeMove(k);
        const bool costed = CostedDodge(k);  // its stamina slider ("Endurance stricte")
        Add({ .id = kCombat[k].id, .name = kCombat[k].name,
              .help = std::strncmp(kCombat[k].id, "melee.free_re9_axe_fin_", 23) == 0
                          ? "Les finishers à la hache de Resident Evil Requiem pour ce cas : debout ceux contre le mur, à genoux ceux qui "
                            "suivent un contre à la hache. Avec une des haches de RE9 en main (ou celle de l'étui), le Finisher sur un Majini "
                            "joue celui de RE9 au lieu du finisher au couteau de RE4 Remake, selon le côté où se trouve Chris (en face, à sa "
                            "gauche, à sa droite). Les réglages de cette ligne valent pour les trois variantes. Ce raccourci le joue sur le "
                            "Majini le plus proche."
                          : std::strcmp(kCombat[k].id, "melee.free_re9_axe_ground") == 0
                          ? "Les Grounds à la hache de Resident Evil Requiem, tous réunis : avec une des haches de RE9 en main (ou celle de "
                            "l'étui), le Ground sur un Majini au sol joue celui de RE9 au lieu de celui au couteau de RE4 Remake, selon qu'il "
                            "est sur le dos ou sur le ventre et la place de Chris (ses pieds, sa tête, à sa gauche, à sa droite). Les réglages "
                            "de cette ligne valent pour les huit. Ce raccourci le joue sur le Majini au sol le plus proche."
                          : std::strcmp(kCombat[k].id, "melee.free_re9_axe_leg_back") == 0
                          ? "Le Leg Back à la hache de Resident Evil Requiem : avec une des haches de RE9 en main, le Leg Back joue le sneak "
                            "kill de RE9 où Chris attrape la tête du Majini à deux mains, le projette au sol et l'achève à la hache, au lieu "
                            "de l'égorgement au couteau. Ce raccourci le joue sur le Majini le plus proche."
                          : std::strcmp(kCombat[k].id, "melee.free_re9_axe_escape") == 0
                          ? "La désaisie à la hache de Resident Evil Requiem : avec « Désaisie au couteau » et une des haches de RE9 en main "
                            "(ou celle de l'étui), se libérer d'une saisie de Majini joue celle de RE9 au lieu de celle au couteau de RE4 "
                            "Remake : Chris repousse le Majini avec la hache ; si les dégâts de cette ligne le tuent, il l'abat d'un coup de "
                            "hache. Ce raccourci la joue sur l'ennemi le plus proche."
                          : std::strcmp(kCombat[k].id, "melee.free_re9_axe_parry") == 0
                          ? "Les contres à la hache de Resident Evil Requiem, tous réunis : avec une des haches de RE9 en main (ou celle de "
                            "l'étui en visée d'étui), une parade au couteau ou façon RE6 sur un Majini joue le contre selon son attaque "
                            "(bras gauche, bras droit, ou le coup de pied contre une arme longue) ; le Majini reste ensuite à genoux, ouvert "
                            "au Finisher, puis se relève. Les autres ennemis gardent le contre au couteau. Les réglages de cette ligne "
                            "(dégâts, critique, tue d'un coup, coût) valent pour les trois. Ce raccourci le joue sur le Majini le plus proche."
                          : std::strncmp(kCombat[k].id, "melee.free_re9_wall_", 20) == 0
                          ? "Une exécution contre un mur de Resident Evil Requiem, jouée sur l'ennemi le plus proche (3 m). Elle se place "
                            "contre un mur quand « Exécutions contre le décor (RE6) » la choisit (sur un ennemi étourdi, avec RE9 dans "
                            "« Exécutions contre un mur ») ; par ce raccourci, Chris la joue là où il est. Un Majini joue l'animation du "
                            "zombie, synchronisée avec Chris, et prend les dégâts. Chris est invincible pendant tout le mouvement. Les "
                            "animations viennent de tes fichiers de RE9 (dossier motions du trainer)."
                          : kCombat[k].victim >= 0
                          ? "Chris joue ce mouvement de Resident Evil 4 sur l'ennemi le plus proche (3 m), tourné vers lui. "
                            "Un Majini joue l'animation du Ganado de Resident Evil 4, synchronisée avec Chris, et prend les "
                            "dégâts du coup ; un autre ennemi est seulement touché par les membres de Chris. Chris est "
                            "invincible pendant tout le mouvement. Les animations viennent de tes jeux (fichiers motions du "
                            "dossier du trainer)."
                          : std::strncmp(kCombat[k].id, "melee.free_leon", 15) == 0 ||
                              std::strncmp(kCombat[k].id, "melee.free_hunk", 15) == 0 ||
                              std::strncmp(kCombat[k].id, "melee.free_krauser", 18) == 0 ||
                              std::strncmp(kCombat[k].id, "melee.free_wesker4", 18) == 0
                          ? (kCombat[k].damage == 0
                                 ? "Chris joue cette animation de Resident Evil 4 sur place, dès qu'on appuie sur le "
                                   "raccourci, pour la voir sur lui (sans ennemi synchronisé) ; il est invincible pendant "
                                   "tout le mouvement."
                                 : "Chris joue ce mouvement de Resident Evil 4 dès qu'on appuie sur le raccourci, tourné "
                                   "vers l'ennemi le plus proche (3 m) : il blesse les ennemis devant lui pendant le coup et "
                                   "il est invincible pendant tout le mouvement. Les animations viennent de tes jeux "
                                   "(fichiers motions du dossier du trainer).")
                          : std::strncmp(kCombat[k].id, "melee.free_chris_wesker_combo", 29) == 0 ? kRe5ComboHelp
                          : std::strstr(kCombat[k].id, "_tag_")
                          ? "Le coup duo de ce personnage en Mercenaries Reunion (fait avec un partenaire dans le jeu), joué "
                            "seul par le joueur 1 dès qu'on appuie sur le raccourci, tourné vers l'ennemi le plus proche "
                            "(3 m) : il blesse l'ennemi que ses mains touchent pendant le coup et il est invincible pendant "
                            "tout le mouvement. L'animation vient des fichiers du jeu (Reunion)."
                          : k == kJoshCounterMove
                          ? "Le Finisher Front de Josh (HEAD CRUSH) joué sur l'ennemi le plus proche (3 m), synchronisé avec "
                            "lui comme la projection de Chris, mais avec ses propres réglages : l'ennemi ne meurt que si les "
                            "dégâts, le critique ou « Tue d'un coup » le décident (sinon il se relève) ; le vrai Finisher "
                            "Front garde les siens. C'est aussi la riposte « Projection de Josh » des parades."
                          : k == kThrow2Move
                          ? "La projection de Jill de la deuxième phase de son combat : Chris bondit en avant en salto vers "
                            "l'ennemi le plus proche (3 m) et, s'il en touche un, le projette. Un Majini ou Jill joue "
                            "l'animation de Chris projeté, synchronisée avec lui, et prend des dégâts ; un autre ennemi est "
                            "seulement placé devant lui. Chris est invincible pendant tout le mouvement."
                          : k == kThrowMove
                          ? "Chris projette l'ennemi le plus proche (3 m) comme il projette Jill dans son combat. Sur Jill c'est la "
                            "vraie projection du jeu ; un Majini joue l'animation de Jill projetée, synchronisée avec "
                            "Chris, et prend des dégâts à la réception ; un autre ennemi est seulement placé devant lui. "
                            "Chris est invincible pendant tout le mouvement. Sans ennemi proche, Chris la joue sur place."
                          : std::strstr(kCombat[k].id, "_re5_combo") != nullptr ? kRe5ComboHelp
                          : std::strncmp(kCombat[k].id, "melee.free_re6_counter_leap", 27) == 0
                          ? "Le contre de Resident Evil 6 contre les ennemis qui sautent (avec une arme à deux mains : sa variante), "
                            "joué tout de suite vers l'ennemi le plus proche (3 m). C'est aussi ce que deviennent la projection de "
                            "Jill et celle de Josh (en mêlée libre, en échange ou en riposte de parade) sur les chiens, les lickers "
                            "et les parasites araignées ou volants. Chris est invincible pendant tout le mouvement."
                          : std::strncmp(kCombat[k].id, "melee.free_re6_", 15) == 0 && kCombat[k].damage > 0
                          ? "Chris joue ce mouvement de Resident Evil 6 dès qu'on appuie sur le raccourci, tourné vers l'ennemi le "
                            "plus proche (3 m) : il blesse les ennemis que ses membres touchent pendant le coup et il est "
                            "invincible pendant tout le mouvement. L'animation vient de tes fichiers de RE6 (motions\\re6_melee.lmt)."
                          : kCombat[k].damage == 0
                          ? "Chris joue ce mouvement sur place, dès qu'on appuie sur le raccourci ; il est invincible pendant "
                            "tout le mouvement."
                          : kCombat[k].behind
                          ? "Coup de pied retourné : Chris le fait sur place, comme un demi-tour, et blesse les ennemis qui "
                            "étaient derrière lui ; il est invincible pendant tout le mouvement."
                          : !kCombat[k].lock
                          ? "Chris joue ce mouvement de Wesker droit devant lui, sans se tourner vers un ennemi, et blesse "
                            "les ennemis devant lui pendant les coups ; il est invincible pendant tout le mouvement."
                          : "Chris joue ce mouvement de Wesker dès qu'on appuie sur le raccourci, tourné vers l'ennemi le "
                            "plus proche (3 m) : il blesse les ennemis devant lui pendant le coup (un Majini est projeté, "
                            "Jill et Wesker réagissent) et Chris est invincible pendant tout le mouvement.",
              // Wesker's dodges in the Dodge sub-tab (user, 2026-10-23); in the free melee (user, 2026-10-27) Jill's throw
              // with the game's moves, her second part's moves and Wesker's strikes in their own sub-tabs.
              // Each character's RE6 counter in his own sub-tab (user, 2026-11-11: "you forgot the characters' counters in each character's
              // free melee list: I cannot set the critical or the power of Leon's or Jake's counter"); the bayonet's stays common.
              .category = std::strstr(kCombat[k].id, "_tag_")                         ? TagCategory(kCombat[k].id)
                          : std::strncmp(kCombat[k].id, "melee.free_chris_", 17) == 0     ? "Mêlée libre Chris"
                          : std::strncmp(kCombat[k].id, "melee.free_sheva_", 17) == 0     ? "Mêlée libre Sheva"
                          : std::strcmp(kCombat[k].id, "melee.free_re6_counter_chris") == 0 ? "Mêlée libre Chris RE6"
                          : std::strcmp(kCombat[k].id, "melee.free_re6_counter_piers") == 0 ? "Mêlée libre Piers RE6"
                          : std::strcmp(kCombat[k].id, "melee.free_re6_counter_jake") == 0  ? "Mêlée libre Jake RE6"
                          : std::strcmp(kCombat[k].id, "melee.free_re6_counter_leon") == 0  ? "Mêlée libre Leon RE6"
                          : std::strcmp(kCombat[k].id, "melee.free_re6_counter_ada") == 0   ? "Mêlée libre Ada RE6"
                          : std::strncmp(kCombat[k].id, "melee.free_re6_chris_", 21) == 0 ? "Mêlée libre Chris RE6"
                          : std::strncmp(kCombat[k].id, "melee.free_re6_piers_", 21) == 0 ? "Mêlée libre Piers RE6"
                          : std::strncmp(kCombat[k].id, "melee.free_re6_sherry_", 22) == 0 ? "Mêlée libre Sherry RE6"
                          : std::strncmp(kCombat[k].id, "melee.free_re6_agent_", 21) == 0 ? "Mêlée libre HUNK"
                          : std::strncmp(kCombat[k].id, "melee.free_re6_common_", 22) == 0 ||
                                    std::strncmp(kCombat[k].id, "melee.free_re6_counter", 22) == 0 ||
                                    std::strncmp(kCombat[k].id, "melee.free_re6_ground_attack_", 29) == 0
                              ? "Mêlée libre RE6"
                          : std::strncmp(kCombat[k].id, "melee.free_re6_leon_", 20) == 0  ? "Mêlée libre Leon RE6"
                          : std::strncmp(kCombat[k].id, "melee.free_re6_helena_", 22) == 0 ? "Mêlée libre Helena RE6"
                          : std::strncmp(kCombat[k].id, "melee.free_re6_jake_", 20) == 0  ? "Mêlée libre Jake RE6"
                          : std::strncmp(kCombat[k].id, "melee.free_re6_ada_", 19) == 0   ? "Mêlée libre Ada RE6"
                          : std::strncmp(kCombat[k].id, "melee.free_re9_", 15) == 0        ? "Mêlée libre Leon RE9"
                          : std::strncmp(kCombat[k].id, "melee.free_leon_dodge", 21) == 0  ? "Dodge"
                          : std::strncmp(kCombat[k].id, "melee.free_leon_r_", 18) == 0     ? "Mêlée libre Leon Remake"
                          : std::strncmp(kCombat[k].id, "melee.free_ada_r_", 17) == 0      ? "Mêlée libre Ada Remake"
                          : std::strncmp(kCombat[k].id, "melee.free_leon", 15) == 0        ? "Mêlée libre Leon"
                          : std::strncmp(kCombat[k].id, "melee.free_hunk", 15) == 0        ? "Mêlée libre HUNK"
                          : std::strncmp(kCombat[k].id, "melee.free_krauser", 18) == 0     ? "Mêlée libre Krauser"
                          : std::strncmp(kCombat[k].id, "melee.free_josh", 15) == 0        ? "Mêlée libre Josh"
                          : kCombat[k].damage == 0 && !ThrowMove(k) && k != kThrow2Move   ? "Dodge"
                          : std::strncmp(kCombat[k].id, "melee.free_wesker", 17) == 0     ? "Mêlée libre Wesker"
                          : std::strncmp(kCombat[k].id, "melee.free_jill1", 16) == 0 ||
                                    std::strncmp(kCombat[k].id, "melee.free_jill2", 16) == 0  ? "Mêlée libre Jill"
                                                                                          : "Mêlée libre",
              .kind = Kind::Action,
              .run = [k, dodge] {
                  // The knife repair's sharpening cut by a dodge or an attack of the free melee (user, 2026-11-17).
                  if (KnifeRepairProgress() >= 0.0f) CutKnifeRepair(kCombat[k].name);
                  if (dodge) return StartCombatMove(k);
                  if (Player1MovePlaying()) return false;
                  if (std::strncmp(kCombat[k].id, "melee.free_re9_axe_fin_", 23) == 0) {  // the variant by player 1's side
                      const uintptr_t p = actors::Player(0), target = NearestTarget();
                      const char* group = kCombat[k].id + 23;
                      const int variant = p && target && IsMajiniEnemy(target)
                                              ? AxeFinisherFor(p, target, std::strncmp(group, "back", 4) == 0, std::strstr(group, "kneel") != nullptr)
                                              : -1;
                      if (variant < 0) {
                          LOG("wesker moves: %s: no Majini near", kCombat[k].name);
                          return false;
                      }
                      RequestCombatMove(variant, target);
                      return true;
                  }
                  if (std::strcmp(kCombat[k].id, "melee.free_re9_axe_escape") == 0) {  // B if it kills, else A
                      const uintptr_t target = NearestTarget();
                      if (!target) return false;
                      RequestCombatMove(CombatIndex(AxeEscapeKills(target) ? "melee.free_re9_axe_escape_b" : "melee.free_re9_axe_escape_a"), target);
                      return true;
                  }
                  if (std::strcmp(kCombat[k].id, "melee.free_re9_axe_parry") == 0) {  // the variant by the Majini's attack
                      const uintptr_t p = actors::Player(0), target = NearestTarget();
                      const int variant = p && target ? AxeCounterMove(p, target) : -1;
                      if (variant < 0) {
                          LOG("wesker moves: %s: no Majini near, or no RE9 axe in hand", kCombat[k].name);
                          return false;
                      }
                      RequestCombatMove(variant, target);
                      return true;
                  }
                  if (std::strcmp(kCombat[k].id, "melee.free_leon_r_decap_ground") == 0 ||
                      std::strcmp(kCombat[k].id, "melee.free_re9_axe_ground") == 0) {  // the variant by the enemy's position (the weapon's)
                      const uintptr_t p = actors::Player(0);
                      float me[3]{};
                      uintptr_t best = 0;
                      float bestDistance = 300.0f;
                      if (p && mem::SafeRead(reinterpret_cast<void*>(p + 0x30), me, sizeof(me)))
                          for (uintptr_t e : actors::Enemies()) {
                              float at[3]{};
                              if (!mem::SafeRead(reinterpret_cast<void*>(e + 0x30), at, sizeof(at)) || !Re4rDecapReady(p, e, false)) continue;
                              const float d = std::hypot(at[0] - me[0], at[2] - me[2]);
                              if (d < bestDistance) bestDistance = d, best = e;
                          }
                      const int variant = best ? Re4rGroundFor(p, best) : -1;
                      if (variant < 0) {
                          LOG("wesker moves: %s: no lying Majini within 3 m for it", kCombat[k].name);
                          return false;
                      }
                      LOG("wesker moves: %s -> %s on %08X", kCombat[k].name, kCombat[variant].name, static_cast<unsigned>(best));
                      return StartCombatMove(variant, best);
                  }
                  if (std::strcmp(kCombat[k].id, "melee.free_re6_common_weapon_steal") == 0) {  // on an armed Majini only
                      // The enemy aimed at (the nearest within 3 m) decides (user, 2026-11-11: "if it has no weapon to steal, its back-up -
                      // the Executioner, a licker, a giant Majini, a bare-handed Majini...; a Majini with a weapon to steal: the steal").
                      const uintptr_t target = NearestTarget();
                      if (const std::string backup = BackupFor(kCombat[k].id, target); !backup.empty()) return RunBackup(backup);
                      if (target && MajiniHoldsStealable(target)) {
                          if (StaminaAllows()) {
                              const bool started = StartCombatMove(k, target);
                              if (started) {
                                  SpendForMove(k);  // a move on a target skips the spend
                                  NotePaid();
                              }
                              return started;
                          }
                          LOG("wesker moves: no stamina, %s instead of the weapon steal", kCombat[kRe6Tired].name);
                          return StartCombatMove(kRe6Tired, 0, true);  // chained: past the red arc's refusal, as the RE6 melee's
                      }
                      LOG("wesker moves: %s: the enemy aimed at (%08X) holds no weapon to steal, no back-up", kCombat[k].name, static_cast<unsigned>(target));
                      return false;
                  }
                  // "Utiliser les back-up" (melee_tuning.cpp): its back-up on an enemy that refuses it.
                  if (const std::string backup = BackupFor(kCombat[k].id, NearestTarget()); !backup.empty())
                      return RunBackup(backup);
                  return StartCombatMove(k);
              },
              .available = [] { return actors::InGame(); },
              .value = costed ? 200.0f : 0.0f, .valueMin = costed ? -100.0f : 0.0f, .valueMax = costed ? 2000.0f : 0.0f,
              .valueFormat = "%.0f pts (stricte)", .negativeText = "blocage seul" });
    }
    OnFrame(TickCombat);
    // RE9's wall executions: one row (kRe9WallRow), its damage choosing the stamps (it kills) or the kicks (it survives, pinned).
    Add({ .id = kRe9WallRow, .name = "Exécution contre un mur (RE9)",
          .help = "Les exécutions contre un mur de Resident Evil Requiem, toutes réunies : avec « Exécutions contre le décor (RE6) » "
                  "(et RE9 dans « Exécutions contre un mur »), sur un ennemi étourdi près d'un mur. Si les dégâts de cette ligne "
                  "(300 x le multiplicateur, ou « Tue d'un coup ») suffisent à le tuer, Chris lui écrase la tête contre le mur au pied "
                  "(sa tête explose) ; sinon il l'y plaque d'un coup de pied qui lui fait ces dégâts sans le tuer, et l'ennemi reste "
                  "plaqué, ouvert au Finisher. La variante (de face, de dos, mur à gauche ou à droite) dépend de la place du mur. Ce "
                  "raccourci la joue sur l'ennemi étourdi le plus proche, contre le mur trouvé.",
          .category = "Mêlée libre Leon RE9", .kind = Kind::Action,
          .run = [] {
              if (Player1MovePlaying()) return false;
              const uintptr_t target = NearestTarget();
              const int k = target ? EnvCachedWall(target) : -1;
              if (k < 0 || !Re9WallOf(kCombat[k].id)) {
                  LOG("wesker moves: Exécution contre un mur (RE9): no staggered enemy at a wall for it (%08X)", static_cast<unsigned>(target));
                  return false;
              }
              RequestCombatMove(k, target);
              return true;
          },
          .available = [] { return actors::InGame(); } });
    // The RE6 parry's counters in the free melee (user, 2026-11-01), their lines tuning the parry's too.
    for (int variant = 0; variant < 2; ++variant) {
        const char* who = variant == 1 ? "Sheva" : "Chris";
        // Named as the parry's riposte list names them (user, 2026-11-11: "I want to set them in the table too" - they were there as
        // "Chris Contre RE6" / "Sheva Contre RE6").
        Add({ .id = kCounterIds[variant], .name = std::string("Contre de ") + who + " (RE5)",
              .help = std::string("Le contre de ") + who + " sur Wesker (dans son combat), joué tout de suite sur l'ennemi "
                      "le plus proche (3 m), tourné vers lui, sans parade ; il est invincible pendant le contre. Ses réglages "
                      "de ce tableau (dégâts, critique, tue d'un coup, réaction) valent aussi pour la parade façon RE6 "
                      "d'un personnage dont le contre est celui de " + who + " (Parade, tableau par personnage).",
              .category = std::string("Mêlée libre ") + who, .kind = Kind::Action,
              .run = [variant] { return !Player1MovePlaying() && PlayFreeCounter(variant); },
              .available = [] { return actors::InGame(); } });
    }
    // Test sliders of the RE4 pairs' placement (user, 2026-10-31: "test sliders, removed afterwards, so that I move Chris
    // and set it perfectly"): Chris moved from the pair's placement when it starts (PairTestOffset). The neck break's
    // removed (user: "well placed" once held on him every frame); the suplex's still there.
    OnRestore([] {  // the drop's prompt released (its button would stay in the level)
        std::lock_guard<std::mutex> guard(g_envLock);
        if (actors::InGame()) ReleaseDropPrompt("trainer unloaded");
        else g_dropPrompt = {};
    });
    OnRestore([] {  // a ground move played faster when the trainer goes: his own time scale back
        if (g_re6SpedPlayer) mem::Write(g_re6SpedPlayer + 0xFD4, g_re6SpedScale);
        g_re6SpedPlayer = 0;
        g_re6Sped = nullptr;
    });
    // "Test : corps à corps de RE6" (RE6's melee motions played one by one, its "Test RE6" sub-tab) removed by the user (2026-11-12).
    static const std::vector<std::string> kStates = { "Head flash", "Recul + head flash", "Arm", "Leg", "Finisher",
        "Recul + Arm (Arm Front de face, Arm Back de dos)", "Recul + Arm Front (natif : head flash de dos)",
        "Recul + Leg (Leg Front de face, Leg Back de dos)", "Recul + Leg Front (de face comme de dos)",
        "Bras + head flash (Arm Back de dos)", "Bras + Arm (Arm Front de face, Arm Back de dos)",
        "Bras + Leg (Leg Front de face, Leg Back de dos)", "Bras + Leg Front (de face comme de dos)",
        "Bras + Finisher", "Genou + head flash (Arm Back de dos)",
        "Genou + Arm (Arm Front de face, Arm Back de dos)", "Genou + Leg (Leg Front de face, Leg Back de dos)",
        "Genou + Leg Front (de face comme de dos)", "Genou + Finisher", "Chute (tir dans la jambe en courant)" };
    static constexpr struct { const char* id; const char* name; const char* help; int value; } kRe6States[4] = {
        { "melee.re6_state_second", "Corps à corps RE6 : réaction au 2e coup",
          "Ce que fait un Majini touché par le 2e coup du combo de la mêlée RE6 (le 1er le fait seulement sursauter).", 10 },
        { "melee.re6_state_staggered", "Corps à corps RE6 : réaction d'un Majini déjà sonné",
          "Un Majini déjà sonné (glissade, tir rapide, tir qui le fait vaciller, Arm Front...) touché par un coup de la mêlée RE6.", 18 },
        { "melee.re6_state_elbow", "Corps à corps RE6 : réaction au coup de coude arrière",
          "Ce que fait un Majini touché par le coup de coude arrière (attaque en reculant).", 18 },
        { "melee.re6_state_sprint", "Corps à corps RE6 : réaction à l'attaque en sprint",
          "Ce que fait un Majini touché par l'attaque en sprint (coup d'épaule, coup de pied sauté...).", 5 },
    };
    for (int i = 0; i < 4; ++i)
        Add({ .id = kRe6States[i].id, .name = kRe6States[i].name, .help = kRe6States[i].help, .category = "Réglages RE6",
              .kind = Kind::Choice, .available = [] { return game::IsSupported(); },
              .choose = [i](int index) {
                  g_re6MeleeState[i] = index;
                  return true;
              },
              .value = static_cast<float>(kRe6States[i].value), .valueMin = 0, .valueMax = 19, .valueFormat = "%.0f",
              .choices = kStates });
    AddPerCharacterToggle("combat.parry_re6_special_", "Contres spéciaux de RE6 (Majini armés)",
                          "Avec la parade façon RE6 : un Majini qui frappe avec un couteau ou une faucille est désarmé et tué avec sa propre arme, un Majini à la bouteille ou qui frappe avec la crosse de son fusil reçoit le contre de l'arme à feu, un Majini à la hache, à la massue ou à la clé reçoit l'un des deux contres de RE6 contre ces armes (au hasard ; dans le second, Chris lui prend son arme). Les armes de Chris sont cachées pendant ces coups. Aussi dans Mêlée libre RE6, avec un raccourci.",
                          "Parade par personnage", "combat.parry_re6_special", true, [](int c, bool on) {
                              g_specialCountersOf[c] = on;
                              return true;
                          });
    AddPerCharacterToggle("combat.parry_re6_disarm_rush_", "Désarmement au couteau : seulement sur les ruées",
                          "Avec les contres spéciaux de RE6 : un Majini au couteau ou à la faucille n'est désarmé que s'il te fonce dessus "
                          "et frappe à la fin de sa ruée (même avec le balayage contre les ruées). Sur ses coups normaux, c'est le contre "
                          "normal de la parade façon RE6.",
                          "Parade par personnage", "combat.parry_re6_disarm_rush", true, [](int c, bool on) {
                              g_disarmRushOnlyOf[c] = on;
                              return true;
                          });
    OnFrame([] {  // player 1's character's
        const int row = std::clamp(Player1SettingsRow(), 0, kMaxSettingsRows - 1);
        g_specialCounters = g_specialCountersOf[row].load(std::memory_order_relaxed);
        g_disarmRushOnly = g_disarmRushOnlyOf[row].load(std::memory_order_relaxed);
    });
    OnRestore([] {  // its jump into the DLL taken out before the DLL goes
        g_leonArmedKnife = 0;
        if (g_knifeFlagPatch) g_knifeFlagPatch->Restore();
    });
    Add({ .id = "melee.leon_alt_knife_slash", .name = "Couteau BSAA et couteau de survie : coup de couteau de Leon (RE4)",
          .help = "Le coup donné en visant avec le couteau BSAA de Chris ou le couteau de survie de RE4 Remake devient le coup de "
                  "couteau de Leon dans RE4, vers le haut, droit devant ou vers le bas selon la caméra comme le coup du jeu. Ses "
                  "dégâts et le moment où il touche restent ceux du jeu, et Chris peut marcher pendant le coup.",
          .category = "Mêlée", .kind = Kind::Toggle,
          .set = [](bool on) {
              g_leonAltSlash = on;
              if (on && (!EnsureSetMotionHook() || !EnsureKnifeArmHook())) return false;
              if (!on) g_leonArmedKnife = 0;
              return true;
          },
          .available = [] { return game::IsSupported(); },
          .defaultOn = true });
    Add({ .id = "melee.re4_front_escape", .name = "Désaisie façon RE4 (Leon)",
          .help = "Quand le joueur 1 se libère d'un Majini qui le tient de face, il joue la libération de Leon dans RE4 (il le "
                  "repousse d'un coup de pied) et le Majini joue son rôle de victime, au lieu de la poussée du jeu. Ses réglages "
                  "sont ceux de « Libération de face de Leon (RE4) » dans l'onglet de Leon de la Mêlée libre. En étant mourant, "
                  "la libération du jeu.",
          .category = "Mêlée", .kind = Kind::Toggle,
          .set = [](bool on) {
              if (on && !EnsureEnemyActionHook()) return false;
              g_re4FrontEscape = on;
              return true;
          },
          .available = [] { return game::IsSupported(); },
          .defaultOn = true });
    {
        Feature& knife = Add({ .id = "melee.knife_grab_escape", .name = "Désaisie au couteau (Leon, RE4 Remake)",
                               .help = "Pendant une saisie dont on peut se libérer (Majini de face ou de dos, chien, langue de licker... et "
                                       "les prises du trainer : saut d'un licker, monstre à la hache, parasite araignée), avec un couteau en "
                                       "main ou dans la place surlignée de l'étui, un prompt « Attaque » apparaît : la touche attaque te "
                                       "libère tout de suite avec la libération au couteau de Leon (RE4 Remake), le couteau en main ; "
                                       "marteler marche toujours. La même animation pour toutes les saisies pour l'instant. Le curseur : "
                                       "les unités de durabilité retirées au couteau (avec « Durabilité du couteau » ; 0 = gratuit), pas "
                                       "d'endurance. En étant mourant, seulement avec « Se débattre en étant mourant ».",
                               .category = "Mêlée", .kind = Kind::Toggle,
                               .available = [] { return game::IsSupported(); },
                               // 0-1000, 20 by default (user, 2026-11-12: "the slider must go from 0 to 1000, the same for every escape;
                               // 20 by default")
                               .value = 20, .valueMin = 0, .valueMax = 1000, .valueFormat = "%.0f u. de durabilité",
                               .defaultOn = true });
        knife.set = [](bool on) {
            if (!SetKnifeGrabEscape(on)) return false;
            g_knifeEscapeOption = on;
            if (!on) g_knifeEscapePending = false;
            return true;
        };
        Feature* const pk = &knife;
        knife.tick = [pk] { TickKnifeGrabEscape(pk->value); };
    }
    Add({ .id = "melee.re4r_back_escape", .name = "Désaisie de dos façon RE4 Remake (Leon)",
          .help = "Quand le joueur 1 se libère d'un Majini qui le tient par derrière, il joue une libération de dos de Leon dans RE4 Remake "
                  "et le Majini joue son rôle de victime, au lieu du coup de coude du jeu (et de la projection de dos). Version A : coup de "
                  "coude puis il le jette au sol. Version B : coup de coude au visage, le Majini reste debout. Leurs réglages sont ceux des "
                  "lignes « Libération de dos de Leon A / B (RE4 Remake) » de l'onglet de Leon (Remake) de la Mêlée libre. En étant "
                  "mourant, la libération du jeu.",
          .category = "Mêlée", .kind = Kind::Choice,
          .available = [] { return game::IsSupported(); },
          .choose = [](int index) {
              if (index > 0 && !EnsureEnemyActionHook()) return false;
              g_re4rBackEscape = index;
              if (!index) g_backEscape = 0;
              return true;
          },
          .value = 1, .valueMin = 0, .valueMax = 3, .valueFormat = "%.0f",
          .choices = { "Non (celle du jeu)", "Version A", "Version B", "Au hasard" } });
    Add({ .id = "melee.re6_series_aim", .name = "Ciblage automatique de la série (RE6)",
          .help = "Les deux coups de la série du corps à corps RE6 (et ceux avec une arme à deux mains) : au début de chaque coup, "
                  "le joueur 1 se tourne vers l'ennemi le plus proche (3 m). Les attaques en sprint, les coups de coude arrière et "
                  "le coup sans endurance restent droit devant lui.",
          .category = "Mêlée", .kind = Kind::Toggle,
          .set = [](bool on) {
              g_re6SeriesAim = on;
              return true;
          },
          .available = [] { return game::IsSupported(); },
          .defaultOn = true });
    Add({ .id = "melee.re6_ground_weapons", .name = "Ground de RE6 avec une arme à deux mains ou le couteau",
          .help = "Le Ground (le coup sur un ennemi à terre) de tous les personnages devient celui de Resident Evil 6 avec une "
                  "arme à deux mains quand le joueur 1 en tient une, et celui au couteau quand il tient le couteau. Sinon, le "
                  "Ground du jeu.",
          .category = "Mêlée", .kind = Kind::Toggle,
          .set = [](bool on) {
              g_re6GroundWeapons = on;
              return true;
          },
          .available = [] { return game::IsSupported(); } });
    Add({ .id = "melee.re6_ground_move", .name = "Au sol : roulade ou dash arrière (RE6)",
          .help = "Couché au sol après une esquive RE6 (visée tenue) : avec gauche ou droite, Chris roule de ce côté ; avec "
                  "arrière, il fait le dash arrière au sol de RE6 (il reste au sol si tu vises encore, sinon il se relève) ; "
                  "avec avant, il se relève vers l'avant et enchaîne une plongée avant (un dash avant) ; sans direction, la "
                  "roulade arrière de relevé le remet debout. Avec « Endurance stricte », chacun coûte le curseur de son "
                  "mouvement (celui de « Esquive avant (RE6) » pour le dash avant).",
          .category = "Dodge", .kind = Kind::Action,
          .run = [] {
              g_re6GroundMoveAsked = GetTickCount() | 1;
              return true;
          },
          .available = [] { return actors::InGame(); } });
    Add({ .id = "melee.re6_crouch", .name = "Se baisser en visant (pose figée)",
          .help = "En visant debout, Chris se baisse (le début de l'esquive basse de RE6) et garde la pose la plus basse tant que "
                  "tu vises ; appuie de nouveau, ou lâche la visée, pour qu'il se relève. L'esquive sur place de RE6 garde sa "
                  "propre touche et remonte toujours.",
          .category = "Dodge", .kind = Kind::Action,
          .run = [] {
              g_re6CrouchAsked = GetTickCount() | 1;
              return true;
          },
          .available = [] { return actors::InGame(); } });
    Add({ .id = "melee.re4r_crouch_walk", .name = "Marche accroupie (RE4 Remake) en lâchant la visée",
          .help = "Avec « Se baisser en visant » : en lâchant la visée, Chris reste accroupi et se déplace accroupi comme Leon dans "
                  "RE4 Remake (attente, marche avant, arrière et de côté) ; en visant de nouveau, il reprend la pose accroupie de RE6 "
                  "pour tirer. Appuie de nouveau sur « Se baisser en visant », ou cours, pour qu'il se relève. Les animations "
                  "viennent du fichier motions\\re4r_crouch.lmt.",
          .category = "Dodge", .kind = Kind::Toggle,
          .set = [](bool on) {
              if (on && !EnsureSetMotionHook()) return false;
              g_re4rCrouch = on;
              if (!on) g_crouchWalk = false;
              return true;
          },
          .available = [] { return game::IsSupported(); }, .defaultOn = true });
    Add({ .id = "player.re4r_walk_diagonals", .name = "Diagonales de marche (RE4 Remake)",
          .help = "Le jeu n'a pas de marche en diagonale : quand Chris marche en diagonale par rapport à son orientation (en visant ou "
                  "non), il joue les marches en diagonale de Leon dans RE4 Remake. Les animations viennent du fichier "
                  "motions\\re4r_crouch.lmt.",
          .category = "Joueur", .kind = Kind::Toggle,
          .set = [](bool on) {
              if (on && !EnsureSetMotionHook()) return false;
              g_walkDiagonals = on;
              return true;
          },
          .available = [] { return game::IsSupported(); }, .defaultOn = true });
    g_bodyDamage = &Add({ .id = "melee.thrown_body_damage", .name = "Dégâts des ennemis projetés sur les autres",
          .help = "Comme dans RE6 : un ennemi projeté (Head Flash de Chris, projections, prises...) blesse les ennemis qu'il "
                  "percute une fois lancé et projette les Majini en l'air. Le curseur règle les dégâts faits à chaque ennemi "
                  "touché. Décoché : les ennemis projetés ne touchent personne.",
          .category = "Mêlée", .kind = Kind::Toggle,
          .set = [](bool) { return true; },
          .available = [] { return game::IsSupported(); },
          .value = 300.0f, .valueMin = 0.0f, .valueMax = 2000.0f, .valueFormat = "%.0f",
          .defaultOn = true });
    Add({ .id = "melee.trainer_grunts", .name = "Sons des mouvements du trainer (cris et impacts)",
          .help = "Le personnage joué pousse un de ses cris (ceux de son Head Flash et de son Arm Front, avec sa propre voix) "
                  "au coup des mouvements du trainer (Wesker, Jill, Leon, HUNK...) et au début de leurs esquives ; quand le "
                  "coup touche, les impacts natifs d'un coup de pied (ou de poing pour la paume) de Wesker pour ses coups, "
                  "de Jill pour les siens, du personnage joué sinon ; le brise-nuque de HUNK fait le craquement du neck break "
                  "de Chris. Le curseur règle le volume (au-delà de 100 %, un limiteur évite la saturation). Les sons "
                  "viennent de tes fichiers du jeu (tools/extract_player_sounds.py).",
          .category = "Mêlée", .kind = Kind::Toggle,
          .set = [](bool on) {
              if (!on) g_gruntGain = 0.0f;
              return true;
          },
          .available = [] { return game::IsSupported(); },
          .value = 30.0f, .valueMin = 10.0f, .valueMax = 800.0f, .valueFormat = "%.0f %%",
          .defaultOn = true });  // 30 % (user: 300 %, 150 %, 100 %, 50 % too loud)
    if (Feature* grunts = Find("melee.trainer_grunts"))
        grunts->tick = [grunts] { g_gruntGain = grunts->value / 100.0f; };
    // The pairs' placement test sliders ("Test suplex de Leon : ...", g_pairTest left at 0) removed by the user (2026-11-12).
    Add({ .id = "melee.no_hand_shake", .name = "Pas de main secouée après un coup de poing",
          .help = "Chris ne secoue plus la main comme s'il s'était fait mal à la fin de certains coups de poing (le contre "
                  "de la parade RE6, son coup de poing de mêlée) : le mouvement s'arrête juste avant et Chris reprend "
                  "la main aussitôt.",
          .category = "Mêlée", .kind = Kind::Toggle,
          .tick = TickHandShakeCut,
          .available = [] { return game::IsSupported(); },
          .defaultOn = true });
    Feature& guardSpeed = Add({ .id = "combat.parry_guard_speed", .name = "Vitesse de la garde de Wesker (parade)",
          .help = "Accélère la garde de Wesker après une parade (riposte « Garde de Wesker ») du facteur du curseur. "
                  "Sans cette option elle est jouée deux fois plus vite. La marche pendant la garde garde son rythme.",
          .category = "Parade", .kind = Kind::Toggle,
          .available = [] { return game::IsSupported(); },
          .value = 3.0f, .valueMin = 1.0f, .valueMax = 5.0f, .valueFormat = "x%.1f" });
    {
        Feature* const gs = &guardSpeed;
        gs->set = [gs](bool on) {
            g_guardSpeed = on ? gs->value : 2.0f;
            return true;
        };
        gs->tick = [gs] { g_guardSpeed.store(gs->value, std::memory_order_relaxed); };
    }
    OnRestore([] {  // unloaded during a guard: its time scale back
        if (g_guardSped) mem::Write(g_guardSped + 0xFD4, g_guardSavedScale);
        g_guardSped = 0;
    });
    Add({ .id = "player.re6_slide_down", .name = "Glissade (RE6) : descente des rebords en glissant",
          .help = "Avec « Glissade (RE6) » : si la glissade arrive à un rebord où le jeu proposerait « Descendre » (même en visant, quand "
                  "les prompts de franchissement sont cachés), Chris descend le rebord en glissant comme dans RE6, sans prompt, et se "
                  "relève en bas.",
          .category = "Dodge", .kind = Kind::Toggle,
          .set = [](bool on) {
              if (on && !EnsureSetMotionHook()) return false;
              g_slideDownOn = on;
              return true;
          },
          .available = [] { return game::IsSupported(); },
          .defaultOn = true });
    Feature& wallRun = Add({ .id = "melee.leon_wall_run", .name = "Esquives de Leon : course murale près d'un mur",
          .help = "Avec le style d'esquive « Dodge Leon » : collé à un mur (devant, derrière ou sur un côté, plus près que la distance du "
                  "curseur), l'esquive devient la course murale de Leon dans la salle des lasers de Resident Evil 4 : Chris se tourne face au "
                  "mur, y monte depuis son dernier pas, fait un salto arrière et retombe à distance du mur. Plus loin d'un mur, les autres "
                  "esquives de Leon restent les mêmes.",
          .category = "Dodge", .kind = Kind::Toggle,
          .set = [](bool on) {
              g_wallRunOn = on;
              return true;
          },
          .available = [] { return game::IsSupported(); },
          .value = 70.0f, .valueMin = 30.0f, .valueMax = 200.0f, .valueFormat = "%.0f cm du mur au plus" });
    g_wallRunFeature = &wallRun;
    Add({ .id = "player.acrobatic_getup", .name = "Relevé acrobatique",
          .help = "Quand Chris se relève après avoir été mis à terre, il le fait avec le relevé de Jill (celui qu'elle "
                  "joue en combat), sur le dos comme sur le ventre. Pas quand il est mourant.",
          .category = "Joueur", .kind = Kind::Toggle,
          .set = [](bool on) {
              if (on && !EnsureSetMotionHook()) return false;
              g_acrobaticGetup = on;
              return true;
          },
          .tick = [] {
              // Jill's damage list in player 1's free bank B (each level loads a new player).
              const uintptr_t p = actors::InGame() ? actors::Player(0) : 0;
              if (!p) return;
              if (!g_jillDamageList) g_jillDamageList = LoadList("uEm83", "pawn\\em\\em83\\motion\\em83dmg");
              uintptr_t list = 0;
              if (g_jillDamageList && mem::Read(p + 0xA88 + 4 * kPlayerJillDamageBank, list) &&
                  list != reinterpret_cast<uintptr_t>(g_jillDamageList))
                  SetBank(p, g_jillDamageList, kPlayerJillDamageBank);
          },
          .available = [] { return actors::InGame(); } });
    Add({ .id = "player.ground_back_roll", .name = "Roulade arrière au sol (RE6)",
          .help = "Quand Chris est mis à terre, tenir la touche de course le relève tout de suite, sans l'attente au sol "
                  "(comme dans RE6) : par défaut sur le dos par la roulade arrière de Lost in Nightmares, sur le ventre par une "
                  "roulade avant ; le choix ci-dessous peut jouer à la place le relevé du jeu ou les relevés acrobatiques.",
          .category = "Joueur", .kind = Kind::Toggle,
          .set = [](bool on) {
              if (on && (!EnsureSetMotionHook() || !EnsurePlayerRequestHook())) return false;
              if (!UsePadMaskForGroundRoll(on) && on) LOG("ground roll: no pad mask hook, the pad's run button not read");
              g_groundRoll = on;
              return true;
          },
          .tick = [] {
              const uintptr_t p = actors::InGame() ? actors::Player(0) : 0;
              if (!p) return;
              // The DLC Wesker's player list in player 1's free bank 7 (each level loads a new player).
              if (!g_ema2PlayerList) g_ema2PlayerList = LoadList("uEma2", "pawn\\em\\ema2\\motion\\ema2_pl");
              uintptr_t list = 0;
              if (!g_ema2PlayerList || !mem::Read(p + 0xA88 + 4 * kPlayerRollBank, list)) return;
              if (list != reinterpret_cast<uintptr_t>(g_ema2PlayerList)) SetBank(p, g_ema2PlayerList, kPlayerRollBank);
              const int style = g_groundGetupStyle.load(std::memory_order_relaxed);
              if (style == 2) {  // the acrobatic getup from the back: Jill's damage list in his free bank B, as "Relevé acrobatique"
                  if (!g_jillDamageList) g_jillDamageList = LoadList("uEm83", "pawn\\em\\em83\\motion\\em83dmg");
                  uintptr_t jill = 0;
                  if (g_jillDamageList && mem::Read(p + 0xA88 + 4 * kPlayerJillDamageBank, jill) &&
                      jill != reinterpret_cast<uintptr_t>(g_jillDamageList))
                      SetBank(p, g_jillDamageList, kPlayerJillDamageBank);
              }
              uint32_t action = 0, motion = 0;
              if (!mem::Read(p + 0xA88 + 4 * kPlayerRollBank, list) || list != reinterpret_cast<uintptr_t>(g_ema2PlayerList) ||
                  !mem::Read(p + 0x10E0, action))
                  return;
              float hip = 0, facing = 0;
              const bool fall = FallAction(action);
              const bool lying = action == 0x95 || (fall && LyingOnBack(p, &hip, &facing));
              static uint32_t loggedFall = 0;  // his landing logged once per fall (the thresholds to tune)
              if (!fall) loggedFall = 0;
              if (fall && hip > 0.0f && hip < 35.0f && loggedFall != action) {  // landed, on his back or not
                  loggedFall = action;
                  mem::Read(p + 0x384, motion);
                  float frame = 0;
                  mem::Read(p + 0x398, frame);
                  LOG("wesker moves: player 1 on the ground in his fall %X (motion %X frame %.0f, hips %.0f cm, facing %.2f)%s",
                      action, motion & 0xFFFF, frame, hip, facing, Player1RunHeld() ? ", run held" : "");
              }
              // Not while the red arc of "Endurance" fills (user, 2026-10-26) - in strict mode only, an RE6 dodge (user, 2026-11-15).
              if (!StaminaAllowsRe6Dodge()) return;
              if (fall && !lying && Player1RunHeld() && LyingFaceDown(p) &&
                  static_cast<int32_t>(GetTickCount() - g_bellyRollAsked.load()) >= 500) {
                  g_bellyRollAsked = GetTickCount() | 1;
                  // The rolls: his forward roll; else his getup from the belly (0x98: the game's own, or the acrobatic one by the motion hook).
                  LOG("wesker moves: player 1 face down (action %X), run held: %s asked (%s)", action, style == 0 ? "forward roll" : "getup 98",
                      RequestPlayer(p, style == 0 ? kForwardRollAction : 0x98) ? "accepted" : "refused");
              }
              if (lying && Player1RunHeld() && static_cast<int32_t>(GetTickCount() - g_groundRollAsked.load()) >= 500) {
                  g_groundRollAsked = GetTickCount() | 1;
                  LOG("wesker moves: player 1 on his back (action %X), run held: getup asked (%s)", action,
                      RequestPlayer(p, 0x97) ? "accepted" : "refused");
              }
          },
          .available = [] { return actors::InGame(); } });
    Add({ .id = "player.ground_getup_style", .name = "Roulade arrière au sol : relevé joué",
          .help = "Avec « Roulade arrière au sol (RE6) » : ce que joue Chris quand la touche de course coupe l'attente au sol. Roulade : "
                  "la roulade arrière de Lost in Nightmares sur le dos, une roulade avant sur le ventre. Relevé du jeu : le relevé normal "
                  "de Chris, tout de suite. Relevé acrobatique : celui de Jill sur le dos, celui de Leon dans la salle des lasers de "
                  "Resident Evil 4 sur le ventre.",
          .category = "Joueur", .kind = Kind::Choice, .available = [] { return actors::InGame(); },
          .choose = [](int index) {
              if (index < 0 || index > 2) return false;
              if (index == 2 && !EnsureSetMotionHook()) return false;
              g_groundGetupStyle = index;
              return true;
          },
          .value = 0, .valueMin = 0, .valueMax = 2, .valueFormat = "%.0f",
          .choices = { "Roulade (RE6)", "Relevé du jeu", "Relevé acrobatique (Jill / Leon)" } });
    Feature& test = Add({ .id = "diag.wesker_move_test", .name = "Essai : mouvement de Wesker / Jill sur Chris (recherche)",
                          .help = "Fait jouer à Chris le mouvement choisi par le curseur (0 garde de Wesker, 1 contre, 2-7 "
                                  "esquives, 8 projection de Chris (sur Jill), 9-11 coups de pied de Wesker, 12 son balayage, 13 sa riposte après une série d'esquives, "
                                  "14-18 les courses murales de Jill (2e phase), 19-22 ses flips arrière possibles, 23-27 ses "
                                  "rondades possibles, 28-32 ses balayages possibles), "
                                  "pour voir s'il passe bien sur son squelette.",
                          .category = "Diagnostic", .kind = Kind::Action,
                          .available = [] { return game::IsSupported(); },
                          .value = 0, .valueMin = 0, .valueMax = static_cast<float>(std::size(kMoves) - 1),
                          .valueFormat = "%.0f" });
    Feature* const pt = &test;
    test.run = [pt] {
        const int k = static_cast<int>(pt->value + 0.5f);
        if (k < 0 || k >= static_cast<int>(std::size(kMoves))) return false;
        const bool ok = PlayWeskerMove(kMoves[k].bank, kMoves[k].index);
        Toast(std::string(i18n::Tr("Mouvement : ")) + kMoves[k].name + (ok ? "" : i18n::Tr(" (échec)")), ok);
        return ok;
    };
}

// ndesu_foot.cpp: Chris's side of the Ndesu's grab (0 held, 1 the struggle's escape, 2 the knife's, 3 eaten), facing `ndesu`, at the next
// render frame (the moves' queue, as Leon's perfect parry), chained (no stamina, from the hit's reaction he is in).
bool StartNdesuGrabMove(int which, uintptr_t ndesu, bool mirror) {
    static constexpr const char* kIds[] = { "melee.ndesu_grab_hold", "melee.ndesu_grab_escape", "melee.ndesu_grab_knife", "melee.ndesu_grab_dead" };
    if (which < 0 || which > 3) return false;
    const int k = CombatIndex(mirror && which == 0 ? "melee.ndesu_grab_hold_m" : kIds[which]);
    if (k < 0) return false;
    RequestCombatMove(k, ndesu);
    g_moveRequestChained = true;
    return true;
}

// ndesu_foot.cpp: Chris's side of the climb on the kneeling Ndesu (0-3 the starts F / B / L / R, 4 the idle, 5-7 the attacks, 8 the end,
// 9 caught on its back and thrown), chained, at the next render frame.
bool StartNdesuClimbMove(int which, uintptr_t ndesu) {
    static constexpr const char* kIds[] = { "melee.ndesu_climb_f", "melee.ndesu_climb_b", "melee.ndesu_climb_l",
                                            "melee.ndesu_climb_r", "melee.ndesu_climb_idle", "melee.ndesu_climb_attack_a",
                                            "melee.ndesu_climb_attack_b", "melee.ndesu_climb_attack_c", "melee.ndesu_climb_end",
                                            "melee.ndesu_climb_thrown" };
    if (which < 0 || which > 9) return false;
    const int k = CombatIndex(kIds[which]);
    if (k < 0) return false;
    (void)ndesu;  // no target: StartCombatMove would turn him to its origin at each part (ndesu_foot.cpp turns him once, at the start)
    RequestCombatMove(k, 0);
    g_moveRequestChained = true;
    return true;
}

// ndesu_foot.cpp: player 1 up from lying on his back (thrown by the Ndesu): RE6's getups, by the direction held (StartRe6Getup).
bool StartGroundGetup(uintptr_t p) { return StartRe6Getup(p, 0); }

// ndesu_foot.cpp: player 1 dead at once, no dying (user, 2026-11-22: "eaten by the Ndesu: dead at once"): health 0 and his die_lie, as the
// Majini's neck break kills him (NeckBreakKill).
bool KillPlayer1Lying(uintptr_t p) {
    if (!p) return false;
    mem::Write<int16_t>(p + 0x1364, 0);
    const int die = PlayerActionNamed(p, "cPlAction_pl_act_die_lie");
    const bool asked = die >= 0 && RequestPlayer(p, static_cast<uint32_t>(die));
    LOG("ndesu grab: player 1 killed (die_lie %X %s)", die, asked ? "asked" : "not asked");
    return asked;
}

// ndesu_foot.cpp: dead in the Ndesu's hand (user, 2026-11-22: "eaten, Chris plays his death on the ground instead of Leon's in the Ndesu's
// hands"): health 0 and his die_lie, whose motion is the move's (`moveId`) held from `frame` (the eaten's last pose: the move's motion
// carries no loop, it stays on its last frame) - the game's death goes on from there, his body where Leon's ends, in the hand.
bool KillPlayer1InMovePose(uintptr_t p, const char* moveId, float frame) {
    const int k = CombatIndex(moveId);
    const uint32_t motion = k >= 0 ? MoveMotion(kCombat[k].bank, kCombat[k].index) : 0;
    if (!p || !motion || !EnsureSetMotionHook()) return KillPlayer1Lying(p);
    mem::Write<int16_t>(p + 0x1364, 0);
    const int die = PlayerActionNamed(p, "cPlAction_pl_act_die_lie");
    g_pendingBegin = frame;
    g_pendingMotion = motion;
    const DWORD now = GetTickCount();
    g_pendingSince = now ? now : 1;
    const bool asked = die >= 0 && RequestPlayer(p, static_cast<uint32_t>(die));
    if (!asked) g_pendingMotion = 0;
    LOG("ndesu grab: player 1 killed in %s's pose (motion %X frame %.0f, die_lie %X %s)", kCombat[k].name, motion, frame, die,
        asked ? "asked" : "not asked");
    return asked;
}

// swaps.cpp's melee swap (user, 2026-11-29: "the melee swap misses many moves, none of RE4 nor RE4 Remake: add the free melee's"): a free
// melee row's kCombat index by its id, -1 unknown.
int CombatMoveIndex(const char* id) {
    for (int k = 0; id && k < static_cast<int>(std::size(kCombat)); ++k)
        if (std::strcmp(kCombat[k].id, id) == 0) return k;
    return -1;
}

// The move a free melee row plays on `target` from the swap (the prompt's enemy, else the nearest), as its own shortcut picks it: the axe
// finishers by player 1's side, the axe escape by its kill, the axe counter by the Majini's attack, the knife / axe Ground by the lying
// enemy, the weapon steal on an armed Majini only; -1 when none fits; any other row itself.
int SwapMoveFor(int k, uintptr_t target) {
    if (k < 0 || k >= static_cast<int>(std::size(kCombat))) return k;
    const char* const id = kCombat[k].id;
    const uintptr_t p = actors::InGame() ? actors::Player(0) : 0;
    if (std::strncmp(id, "melee.free_re9_axe_fin_", 23) == 0 && !AxeVariantId(id)) {
        if (!p || !target || !IsMajiniEnemy(target)) return -1;
        const char* const group = id + 23;
        return AxeFinisherFor(p, target, std::strncmp(group, "back", 4) == 0, std::strstr(group, "kneel") != nullptr);
    }
    if (std::strcmp(id, "melee.free_re9_axe_escape") == 0)
        return target ? CombatIndex(AxeEscapeKills(target) ? "melee.free_re9_axe_escape_b" : "melee.free_re9_axe_escape_a") : -1;
    if (std::strcmp(id, "melee.free_re9_axe_parry") == 0) return p && target ? AxeCounterMove(p, target) : -1;
    if (std::strcmp(id, "melee.free_leon_r_decap_ground") == 0 || std::strcmp(id, "melee.free_re9_axe_ground") == 0)
        return p && target && Re4rDecapReady(p, target, false) ? Re4rGroundFor(p, target) : -1;
    if (std::strcmp(id, "melee.free_re6_common_weapon_steal") == 0) return target && MajiniHoldsStealable(target) ? k : -1;
    return k;
}
}  // namespace features
