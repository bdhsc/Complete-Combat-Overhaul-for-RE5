// The Ndesu (uEm45, chapter 2-3) fought on foot: its own AI only knows the truck (user, 2026-11-21: "the most important next step is
// that the Ndesu tries to attack the real characters: now it can be killed while it does nothing").
//
// Its AI is the level's data (cAIFSM): recorded on foot (research/ndesu/rec_foot2.txt, research/ndesu/rec_ndesu.py --fast), it keeps
// facing the truck (about -54 degrees from (3613, -4801)) whatever player 1 does, attacks only what stands in front of it within ~4.5 m
// (it did hit player 1 there), and with player 1 beside or behind it (120-145 degrees off its facing) it only plays its Move 1 / Move 2,
// small steps into the truck. Its Turn actions (8 / 9 / A, cEm45ActTurn, init VA 0x8E4E40) are not aimed: each plays a fixed turning
// motion (tables VA 0xF83DE0 / 0xF83DF8 / 0xF83E10 by the action's index), the AI never asks them on foot. Each action ends with its
// motion (+0x388 bit 2 -> +0x1BA0 = 1).
//
// So on foot (inventory.cpp NdesuOnFootTick: room 0x6F, player 1 on no turret) this drives it through its own RequestAction (vtable
// +0xDC), only between its actions (Wait 0, Move 1-7): the nearest player on foot off its facing by more than 40 degrees -> the Turn
// whose measured rotation fits best (each Turn's rotation learned the first time it plays: logged), in front and near -> its slam D
// (the attack that reaches the ground; B and C pass over a player on foot), in front and far -> Move 1 forward,
// very far -> its Tackle E (the charge: kept, user 2026-11-21 "the charge is cool"; the truck it may ram is protected meanwhile,
// player.cpp ProtectArenaTruck - its death ends the game for both players). Its own attacks and turns at the truck are taken over.
#include "common/actors.hpp"
#include "common/features.hpp"
#include "common/game.hpp"
#include "common/i18n.hpp"
#include "common/log.hpp"
#include "common/mem.hpp"
#include "common/wav.hpp"

#include <windows.h>
#include <imgui.h>
#include <MinHook.h>

#include <string>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <mutex>

namespace features {
const char* UnitClassName(uintptr_t object);  // parry.cpp: its DTI class name
bool JointWorldById(uintptr_t unit, uint8_t id, float (&out)[3]);  // wesker_moves.cpp: a joint's world place by its id
bool SetUnitTimeBoost(uintptr_t unit, float factor);              // time_speed.cpp: one unit's frame time multiplied, 0 = none
uintptr_t HitAttacker(uintptr_t hit);                             // parry.cpp: the unit a hit comes from (VA 0x849530)
uint32_t GiganteMotion(uintptr_t enemy, uint16_t index);          // re6_motions.cpp: re4r_gigante.lmt's motion in its lists
bool EnsureSetMotionHook();                                       // swaps.cpp: the actor SetMotion hook
bool StartNdesuGrabMove(int which, uintptr_t ndesu, bool mirror);  // wesker_moves.cpp: Chris's side of its grab (next render frame)
bool StartNdesuClimbMove(int which, uintptr_t ndesu);  // wesker_moves.cpp: Chris's side of the climb on its plaga (next render frame)
bool StartGroundGetup(uintptr_t p);                    // wesker_moves.cpp: RE6's getups from his back (thrown by it)
bool AllActionsOnA();                                  // quick_knife.cpp: "Toutes les actions sur A (manette)" on
bool Player1PadInUse();                                // movement.cpp: player 1 plays on a pad
uint32_t ClimbMotion(uint16_t index, bool quiet);       // re6_motions.cpp: its motion in player 1's lists
void SpawnUnitHit(uintptr_t unit, const float* point, const float* from, int sprays, uint32_t flags, uint32_t x);  // quick_knife.cpp: a hit's sound and effects
bool KillPlayer1Lying(uintptr_t p);                               // wesker_moves.cpp: dead at once, no dying
void SetNdesuGrabPrompts(float gauge, bool knife);                // licker.cpp: the grab's prompts (gauge < 0 hidden)
int GrabStrugglePresses();                                        // licker.cpp: the struggle's presses this frame
bool GrabAttackPressed();                                         // licker.cpp: the attack key pressed
bool GrabKnifeUsable();                                           // licker.cpp: a knife to escape with (in hand or the highlighted place)
float GrabTimeFactor();                                           // licker.cpp: the game's time (0 paused / in the background)
void LogGrabKnife(const char* why);                               // licker.cpp: research, what the knife check saw
bool KillPlayer1InMovePose(uintptr_t p, const char* moveId, float frame);  // wesker_moves.cpp: dead, held in a move's pose
bool EnsurePlayerContactHook();                                   // player.cpp: cObjAdj contacts (none with the Ndesu holding him)
bool EnemiesSparePlayer(int i);                                   // enemies.cpp: "Ne pas attaquer le joueur 1 / 2" on
void SetCameraRaise(float cm);                                    // camera.cpp: the camera raised (0 gives it back)
bool EnsureNdesuDamageHooks();                                    // player.cpp: the Ndesu's own Damage hooks (body, parasites)
bool OnArenaTurret();                                             // inventory.cpp: player 1 on a turret of the truck in its arena
float ArenaRemountDistance();                                     // inventory.cpp: player 1 from his place by the truck, -1 if not on foot
float ArenaRemountDistanceOf(int who);                            // inventory.cpp: the same for player 2 (a person here)
bool OnArenaTurretOf(int who);                                    // inventory.cpp: player 1 / 2 on a turret of the truck
bool Player2PadInUse();                                           // movement.cpp: a person playing player 2 here, on a pad
bool Player2Local();                                              // player.cpp: a person plays player 2 on this computer
bool SplitViewport(int v, float& x, float& y, float& w, float& h);  // camera.cpp: the local co-op split screen's parts
void AskNdesuRemount();                                           // inventory.cpp: both back on the turrets (game thread)
bool RawButtonHeld(int button, int pad);                          // quick_knife.cpp: a game button as the player really holds it
int Player1Pad();                                                 // movement.cpp
bool PlayerInfiniteHealth(int index);                             // player.cpp: "Santé infinie"
bool PlayerInvincible(int index);                                 // player.cpp: "Invincible"
bool Player1DodgeHidden();                                        // player.cpp: a dodge's window / a perfect dodge
bool ParriedWithin(DWORD ms);                                     // parry.cpp: a parry fired lately
bool PadHeldMask(uint32_t& mask);                                // movement.cpp: player 1's pad held mask (false off a pad)
void KnifeWearUnits(int player, float units, const char* what);  // knife_icon.cpp: "Durabilité du couteau"

namespace {
// The driver's clock, the game's time (user, 2026-11-22: "in the pause my health went on dropping and the timer before it eats me went
// on: when the time is stopped by the inventory or the pause, the grab must stop too, as usual"): real milliseconds times licker.cpp's
// GameTimeFactor (0 in the pause menu, with the game in the background or the inventory's stopped time; the world's speed otherwise), read
// on the render thread (GrabInputTick). Every timer of the driver, of its Gigante moves and of its grab counts it (game thread).
std::atomic<float> g_timeFactor{ 1.0f };
std::atomic<float> g_ndesuPower{ 1.0f };    // "Combat du Ndesu à pied : puissance des armes" (NdesuWeaponDamage), 1 = off
std::atomic<uintptr_t> g_powerBody{ 0 };    // the Ndesu fought on foot (the driver on), 0 if none
ULONGLONG g_clockReal = 0;
double g_clock = 0.0;
ULONGLONG DriverNow() {
    const ULONGLONG real = GetTickCount64();
    if (!g_clockReal) g_clock = static_cast<double>(real);
    else g_clock += static_cast<double>(std::min<ULONGLONG>(real - g_clockReal, 100)) * g_timeFactor.load(std::memory_order_relaxed);
    g_clockReal = real;
    return static_cast<ULONGLONG>(g_clock);
}

constexpr uint32_t kWait = 0x0, kMoveLast = 0x7, kMoveForward = 0x1, kTurnFirst = 0x8, kTurnCount = 3, kSlam = 0xD, kTackle = 0xE;
constexpr float kTurnFrom = 40.0f;     // degrees off its facing: turn
constexpr float kAttackReach = 500.0f;  // cm: in front and nearer, attack
// Its kick B is a high kick (the truck's turret height): measured 2026-11-21 ("kick research" lines), its foot passes 2.4-3.7 m up over a
// player standing 2.6-3.8 m away (no hit, "it goes through Chris"), and comes down onto him from 4.4-4.6 m (both hits). So the kick from
// 4.2 m on, the slam nearer.
constexpr float kKickFrom = 420.0f;
constexpr uint32_t kKick = 0xB, kSwing = 0xC;
// Its attacks in reach drawn by weight (user, 2026-11-22: "it chains mostly slams: better mostly swings and kicks - I do not want the
// slam removed, but even sped up it is slow and easy to avoid"): kick 40 %, arm swing 40 %, slam 20 %. Then (user, 2026-11-22: "it still
// plays its native arm swing now and then: remove it, that one can never hit") the swing is out: kick 2 parts, slam 1, and its own swing
// is cut when its AI asks it.
constexpr int kKickWeight = 67, kSwingWeight = 0;
constexpr float kTackleFrom = 1100.0f;  // cm: in front and farther, charge
// Its errands on the truck (research/ndesu/rec_truck3 / rec_truck4): its own Move 5 walks it to a rock (then its Pickup 14 digs it out
// and throws it), its own Move 7 to a pole (then its Pillar 16 tears it out, its PoleAtk 12 / 13 swing it, 6.4-8.2 m from the player).
constexpr uint32_t kRockMove = 0x5, kPoleMove = 0x7, kPoleAtk = 0x12, kPoleAtkDown = 0x13, kPickup = 0x14, kPickup2 = 0x15, kPillar = 0x16;
constexpr float kPoleReach = 850.0f;   // cm: its pole's swings from this far

struct Driver {
    uintptr_t body = 0;
    ULONGLONG findAt = 0, nextAsk = 0, nextAttack = 0, nextTackle = 0;
    int attacks = 0;
    uint32_t lastAction = 0xFFFFFFFF;
    int turning = -1;            // the Turn asked (0..2) while it plays, -1 none
    float turnStart = 0.0f;      // its facing when that Turn began
    bool turnBegun = false;
    // Each Turn's rotation, degrees (measured 2026-11-21: 8 -90, A +178; 9 the mirror of 8), measured again as they play.
    float turns[kTurnCount] = { -90.0f, 90.0f, 180.0f };
    bool measured[kTurnCount] = {};
    uint32_t asked = 0xFFFFFFFF;  // the last action this asked, and when (its own attacks told apart)
    ULONGLONG askedAt = 0, lastTick = 0;
    bool chargeLocked = false;    // its charge running: steered at a fixed point straight ahead
    bool chargeSawStart = false;  // this charge's own wind-up / run start seen (its action object's phase byte is the last charge's until)
    float chargePoint[3]{};
    float chargeFrom[3]{}, chargeDir[2]{}, chargeReach = 0.0f;  // where its run began, its direction, how far it runs
    bool chargeStopped = false;
    // Research (user, 2026-11-21: "its kick touches Chris and goes through him without damage", then "the kick hit me there"): per kick,
    // the distance at its start, how near its feet came to player 1 (joints 20 / 21 / 24 / 25) and at what height, his health and action.
    uint32_t playerAction[2] = { 0xFFFFFFFF, 0xFFFFFFFF };  // each player's action last frame (its blows' throws)
    bool kicking = false;
    float kickStart = 0.0f, kickNearest = 1e9f, kickNearestY = 0.0f;
    int kickJoint = -1;
    int16_t kickHealth = 0;
    uint32_t kickWorstAction = 0;
    float chargeBest = 0.0f;      // its farthest progress along the run, and when it last grew (a wall: none for 0.5 s)
    ULONGLONG chargeBestAt = 0;
    bool plagaHeld = false;       // its plaga's time on the ground set (HoldPlagaDown)
    ULONGLONG nextFar = 0;        // its next attack from afar (kFar)
    int lastFar = -1;             // the last one (kFar index): its chance halved next time
    // Its errands (kRockMove / kPoleMove): the Move left to it, until when; its pole in hand after its Pillar, the pole blows dealt.
    uint32_t errand = 0;
    ULONGLONG errandUntil = 0, errandLogAt = 0, pillarAt = 0;
    bool pole = false;
    int poleBlows = 0;
    uintptr_t poleWalk = 0;       // the pole it is walked to (FindPole), until when
    ULONGLONG poleWalkUntil = 0;
};
Driver g;

// Its next pole (user, 2026-11-23: "it never picked up a pole in all my fights on foot"): its Pillar (cEm45ActPillar init VA 0x8E5DC0)
// takes pole number [body + 0x1F7C] itself by VA 0x8E07E0 -> VA 0x7F2FD0 thiscall(manager [RVA 0xDB2200], int8 0, int16 n) ret 8 (the
// manager's units of its class with +0xD50 0 and +0xD54 n): 0, then 1, none from 2 - its rock pickups count there too (VA 0x8E2BF0).
// Its own Move is one walk cycle (VA 0x8E0F50 ends with its motion) and its AI never sends it to a pole on foot: walked there by this driver.
uintptr_t FindPole(uintptr_t body) {
    uint32_t n = 0;
    uintptr_t manager = 0;
    if (!body || !mem::Read(body + 0x1F7C, n) || !mem::Read(reinterpret_cast<uintptr_t>(mem::Rva(0xDB2200)), manager) || !manager) return 0;
    using FindFn = uintptr_t(__fastcall*)(void* manager, void* edx, int8_t group, int16_t number);
    const auto find = reinterpret_cast<FindFn>(mem::Rva(0x3F2FD0));
    for (; n < 2; ++n) {
        uintptr_t pole = 0;
        __try {
            pole = find(reinterpret_cast<void*>(manager), nullptr, 0, static_cast<int16_t>(n));
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            return 0;
        }
        if (pole) return pole;
    }
    return 0;
}
constexpr float kPillarReach = 400.0f;  // cm from its pole: its Pillar asked
// Its pole in hand as the game holds it (user, 2026-11-23: "it does not let go of the pole but goes on attacking as if it had" - this driver
// let go of it after 3 blows; "normally it must be staggered to drop it"): held at +0x1B6C with +0x1BB4 bit 3 (its Pillar's, VA 0x8E5DC0),
// both cleared by the game when it lets go (staggered: VA 0x8E18F0; broken on the truck by its downward swing: VA 0x8E317E).
bool HoldsPole(uintptr_t body) {
    uintptr_t held = 0;
    uint32_t flags = 0;
    return body && mem::Read(body + 0x1B6C, held) && held && mem::Read(body + 0x1BB4, flags) && (flags & 8);
}
// Its pole broken on the ground by its downward swing (user, 2026-11-23: "yes, break it on the ground"), as its PoleAtk's update does when
// that swing hits the truck ([pole + 0x12B0] the truck, VA 0x8E317E; not faked: its hit shape [pole + 0x12B4] is read right after): the
// break effect (VA 0x7723E0 thiscall(effects [VA 0x1249C5C], {3, 0, 0x45, 0x3C}, body, 0, zero vector VA 0x1249CF0, 4, VA 0x10E3BB0)
// ret 0x18), the pole broken (VA 0xBBF000 thiscall(pole): let go of by its holder, +0x1C88 1, +0x16 1), its holder's +0x1F5C / +0x1B6C 0
// and +0x1BB4 bit 3 off, the swing's own pole (its action object +0x20) 0. At its motion's impact (0x13: the 0x4000000 event, frame 98).
constexpr float kPoleImpactFrame = 98.0f;
bool BreakPole(uintptr_t body) {
    uintptr_t pole = 0, effects = 0, actions = 0, swing = 0;
    if (!body || !mem::Read(body + 0x1B6C, pole) || !pole) return false;
    mem::Read(reinterpret_cast<uintptr_t>(mem::Rva(0xE49C5C)), effects);
    uint32_t params[4] = { 3, 0, 0x45, 0x3C };
    using EffectFn = void(__fastcall*)(void* effects, void* edx, uint32_t* params, uintptr_t unit, uint32_t zero, const void* at, uint32_t four,
                                       const void* name);
    using BreakFn = void(__fastcall*)(void* pole, void* edx);
    __try {
        if (effects)
            reinterpret_cast<EffectFn>(mem::Rva(0x3723E0))(reinterpret_cast<void*>(effects), nullptr, params, body, 0, mem::Rva(0xE49CF0), 4,
                                                             mem::Rva(0xCE3BB0));
        reinterpret_cast<BreakFn>(mem::Rva(0x7BF000))(reinterpret_cast<void*>(pole), nullptr);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        LOG("ndesu driver: its pole's break faulted");
        return false;
    }
    uint32_t flags = 0;
    mem::Write<uintptr_t>(body + 0x1F5C, 0);
    mem::Write<uintptr_t>(body + 0x1B6C, 0);
    if (mem::Read(body + 0x1BB4, flags)) mem::Write<uint32_t>(body + 0x1BB4, flags & ~8u);
    if (mem::Read(body + 0x10DC, actions) && actions && mem::Read(actions + 4 * kPoleAtkDown, swing) && swing) mem::Write<uintptr_t>(swing + 0x20, 0);
    return true;
}

float Wrap(float a) {
    while (a > 180.0f) a -= 360.0f;
    while (a < -180.0f) a += 360.0f;
    return a;
}

// Its facing (world matrix z row +0xC0 / +0xC8) in degrees, atan2(x, z) as research/ndesu/rec_ndesu.py.
bool Facing(uintptr_t unit, float& degrees) {
    float x = 0.0f, z = 0.0f;
    if (!mem::Read(unit + 0xC0, x) || !mem::Read(unit + 0xC8, z) || (x == 0.0f && z == 0.0f)) return false;
    degrees = std::atan2(x, z) * 57.29578f;
    return true;
}

bool Place(uintptr_t unit, float (&p)[3]) { return mem::SafeRead(reinterpret_cast<void*>(unit + 0x30), p, sizeof(p)); }

bool Request(uintptr_t unit, uint32_t action) {
    using RequestFn = bool(__fastcall*)(void* self, void* edx, int action, int flag, int a, int b, int c);
    uintptr_t vtable = 0, fn = 0;
    if (!mem::Read(unit, vtable) || !mem::Read(vtable + 0xDC, fn) || !fn) return false;
    __try {
        return reinterpret_cast<RequestFn>(fn)(reinterpret_cast<void*>(unit), nullptr, static_cast<int>(action), 1, 0, -1, 0);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// Its steering point (user, 2026-11-21: "the charge still turns it toward the truck"; research/ndesu/aimpoint.py): its Move, Tackle and
// Attack updates turn it toward +0x1B80 / +0x1B84 / +0x1B88 at a rate (VA 0x9DAD90, thiscall(enemy, float rate) ret 4, every enemy's),
// a point its AI keeps at the truck's place (3130, 0, -4445) - written all over the enemies' AI (VA 0x9D0968..0x9DB2CB). On foot the
// point is the target player's place, written by this hook just before it steers (the game thread).
using SteerFn = void(__fastcall*)(void* self, void* edx, float rate);
SteerFn g_steer = nullptr;
uintptr_t g_steerBody = 0;          // the Ndesu driven, 0 none (game thread)
float g_steerAt[3]{};               // the target player's place

void __fastcall HookSteer(void* self, void* edx, float rate) {
    if (g_steerBody && reinterpret_cast<uintptr_t>(self) == g_steerBody)
        mem::SafeWrite(reinterpret_cast<void*>(g_steerBody + 0x1B80), g_steerAt, sizeof(g_steerAt));
    g_steer(self, edx, rate);
}

bool EnsureSteerHook() {
    if (g_steer) return true;
    uint8_t* const target = mem::Rva(0x5DAD90);
    static constexpr uint8_t kExpected[] = { 0x55, 0x8B, 0xEC, 0x83, 0xE4, 0xF0, 0x83, 0xEC, 0x2C };
    if (!mem::IsGameCode(target, sizeof(kExpected)) || std::memcmp(target, kExpected, sizeof(kExpected)) != 0) {
        LOG("ndesu driver: unexpected bytes at the steering %s", mem::Hex(target, sizeof(kExpected)).c_str());
        return false;
    }
    void* original = nullptr;
    const MH_STATUS created = MH_CreateHook(target, reinterpret_cast<void*>(&HookSteer), &original);
    if ((created != MH_OK && created != MH_ERROR_ALREADY_CREATED) || MH_EnableHook(target) != MH_OK) return false;
    g_steer = reinterpret_cast<SteerFn>(original);
    LOG("ndesu driver: steering hook installed at %p", target);
    return true;
}

// Its kneel's cutscene only the first time (user, 2026-11-22: "the first one plays and I see it, all the others gameplay, no cutscene").
// VA 0x8E4880 (thiscall(Ndesu, bool on), ret 4; called by its damage 19's init with 1, by its plaga's phase 1 with 0): with 1 and its
// +0x1F80 at 0 it starts sCamera's animation camera on its target (VA 0x76D920(target, 1): uCameraCallback) and the game's flag 0x200
// (VA 0x726120), sets +0x1F80; with 0 and +0x1F80 set it ends them (VA 0x76D7A0, VA 0x715A30). Both are skipped when +0x1F80 already
// holds what is asked: from the second kneel on foot it is set to 1 before the start (no camera) and back to 0 before the end (nothing to
// end); the rest (the players' flags, its own part VA 0x8E20C0, the truck's shapes) as the game does it.
// Its kneels' own event cameras too (2026-11-22, user: "the other kneels still have a cutscene, no control, the camera looking at the Ndesu
// only" - the hook above skipped its camera there): three of its damage actions' inits (functions VA 0x8E2300 / 0x8E2660 / 0x8E2990) play
// an event camera motion (0xFC9 / 0xFCC / 0xFCE), then "push eax; mov ecx, edi; call 0x76D920 (sCamera's animation camera on its target,
// 0); mov ecx, [0x12340A4]; push 0x200; call 0x726120 (the event flag, ret 4)" - 24 bytes, NOPs once its first kneel is over (the pushes go
// with their calls: the stack stays as it was).
mem::Patch g_kneelCamera1("ndesu.kneel_camera_1", 0x4E23CB,
                          { 0x50, 0x8B, 0xCF, 0xE8, 0x4D, 0xB5, 0xE8, 0xFF, 0x8B, 0x0D, 0xA4, 0x40, 0x23, 0x01, 0x68, 0x00, 0x02, 0x00, 0x00, 0xE8, 0x3D, 0x3D, 0xE4, 0xFF },
                          std::vector<uint8_t>(24, 0x90));
mem::Patch g_kneelCamera2("ndesu.kneel_camera_2", 0x4E2728,
                          { 0x50, 0x8B, 0xCF, 0xE8, 0xF0, 0xB1, 0xE8, 0xFF, 0x8B, 0x0D, 0xA4, 0x40, 0x23, 0x01, 0x68, 0x00, 0x02, 0x00, 0x00, 0xE8, 0xE0, 0x39, 0xE4, 0xFF },
                          std::vector<uint8_t>(24, 0x90));
mem::Patch g_kneelCamera3("ndesu.kneel_camera_3", 0x4E2A4D,
                          { 0x50, 0x8B, 0xCF, 0xE8, 0xCB, 0xAE, 0xE8, 0xFF, 0x8B, 0x0D, 0xA4, 0x40, 0x23, 0x01, 0x68, 0x00, 0x02, 0x00, 0x00, 0xE8, 0xBB, 0x36, 0xE4, 0xFF },
                          std::vector<uint8_t>(24, 0x90));
bool g_kneelCamerasOff = false;

void KneelCameras(bool off) {
    if (off == g_kneelCamerasOff) return;
    const bool ok = off ? mem::ApplyAll({ &g_kneelCamera1, &g_kneelCamera2, &g_kneelCamera3 })
                        : mem::RestoreAll({ &g_kneelCamera1, &g_kneelCamera2, &g_kneelCamera3 });
    if (ok) g_kneelCamerasOff = off;
    LOG("ndesu driver: its kneels' event cameras %s (%s)", off ? "off: gameplay" : "given back", ok ? "ok" : "FAILED");
}

using KneelCutsceneFn = void(__fastcall*)(void* ndesu, void* edx, uint32_t on);
KneelCutsceneFn g_kneelCutscene = nullptr;
std::atomic<bool> g_onFootFight{ false };  // the driver on (NdesuDriverTick)
int g_kneelCutscenes = 0;                  // game thread: kneel cutscenes asked in this fight
bool g_firstKneelDone = false;             // its first kneel over in this fight (NdesuKneelWatch)
bool g_kneelCutsceneSkipped = false;

std::atomic<bool> g_kneelSkip{ false };  // NdesuKneelWatch: its kneels' cutscenes skipped now

void __fastcall HookKneelCutscene(void* ndesu, void* edx, uint32_t on) {
    const uintptr_t self = reinterpret_cast<uintptr_t>(ndesu);
    if (self) {
        if (on & 0xFF) {
            ++g_kneelCutscenes;
            // Every kneel on foot, the first one too (user, 2026-11-22: "remove the first cutscene too, but only on foot" - its camera went
            // into the scenery, the game's HUD laid out as in co-op); on the truck all but the first ("the others can go, even on the
            // truck"): NdesuKneelWatch.
            if (g_kneelSkip.load(std::memory_order_relaxed)) {
                mem::Write<uint8_t>(self + 0x1F80, 1);
                g_kneelCutsceneSkipped = true;
                LOG("ndesu driver: its kneel's cutscene %d skipped (gameplay)", g_kneelCutscenes);
            } else {
                LOG("ndesu driver: its kneel's cutscene %d plays (its first kneel)", g_kneelCutscenes);
            }
        } else if (g_kneelCutsceneSkipped) {
            mem::Write<uint8_t>(self + 0x1F80, 0);
            g_kneelCutsceneSkipped = false;
        }
    }
    g_kneelCutscene(ndesu, edx, on);
    // Skipped: the players not left paused either (its players' loop VA 0xB5C470 sets [[P+0x2D64]+0x220+0x404] = on, the game's "paused"
    // test VA 0xB5C490: user, 2026-11-22, "I cannot move while the camera focuses on the Ndesu").
    if (self && (on & 0xFF) && g_kneelCutsceneSkipped)
        for (int i = 0; i < 2; ++i) {
            uintptr_t intel = 0;
            const uintptr_t p = actors::Player(i);
            if (p && mem::Read(p + 0x2D64, intel) && intel) mem::Write<uint8_t>(intel + 0x220 + 0x404, 0);
        }
}

// Every camera the Ndesu's code starts (2026-11-22, user: "the first kneel's cutscene still started: I cannot move while the camera
// focuses on the Ndesu" - logged: the cutscene hook above skipped its own, another came at once): sCamera's animation camera start VA
// 0x76D920 (thiscall(sCamera, target, flag), ret 8; callers in its code VA 0x8E23CE / 0x8E272B / 0x8E2A50 (patched out above), 0x8E48AD,
// 0x8ED091, 0x8EE5D3) - refused when called from its code (VA 0x8E0000-0x8F0000) while its kneels' cutscenes are skipped; every call
// from there logged with its caller (research).
using CameraStartFn = void(__fastcall*)(void* camera, void* edx, uintptr_t target, int flag);
CameraStartFn g_cameraStart = nullptr;

void __fastcall HookCameraStart(void* camera, void* edx, uintptr_t target, int flag) {
    const uintptr_t caller = reinterpret_cast<uintptr_t>(_ReturnAddress());
    const uintptr_t base = reinterpret_cast<uintptr_t>(mem::Base());
    if (caller >= base + 0x4E0000 && caller < base + 0x4F0000) {
        const bool skip = g_kneelSkip.load(std::memory_order_relaxed);
        const char* name = target ? UnitClassName(target) : nullptr;
        LOG("ndesu camera: an animation camera on %08X (%s, %d) from VA %06X: %s", static_cast<unsigned>(target), name ? name : "?", flag,
            static_cast<unsigned>(caller), skip ? "refused (gameplay)" : "started");
        if (skip) return;
    }
    g_cameraStart(camera, edx, target, flag);
}

bool EnsureCameraStartHook() {
    if (g_cameraStart) return true;
    uint8_t* const target = mem::Rva(0x36D920);
    static constexpr uint8_t kExpected[] = { 0x56, 0x8B, 0xF1, 0xE8 };
    if (!mem::IsGameCode(target, sizeof(kExpected)) || std::memcmp(target, kExpected, sizeof(kExpected)) != 0) {
        LOG("ndesu camera: unexpected bytes at the animation camera's start %s", mem::Hex(target, sizeof(kExpected)).c_str());
        return false;
    }
    void* original = nullptr;
    const MH_STATUS created = MH_CreateHook(target, reinterpret_cast<void*>(&HookCameraStart), &original);
    if ((created != MH_OK && created != MH_ERROR_ALREADY_CREATED) || MH_EnableHook(target) != MH_OK) return false;
    g_cameraStart = reinterpret_cast<CameraStartFn>(original);
    LOG("ndesu camera: animation camera start hook installed at %p", target);
    return true;
}

// Its motions' own cameras (2026-11-22, user: "the cutscene again" - logged at its kneel, right after the skipped one above: a camera
// request on the Ndesu itself, callback VA 0xB54730, priority 4): every unit's motion camera VA 0xB56310 (thiscall(unit); a motion
// carrying a camera, +0x388 bit 0x2: +0x1078 set, then its view's VA 0x8380C0(callback 0xB54730, unit, 4), the handle at +0x107C) is not
// run for the Ndesu while it is fought on foot (its cameras freeze the player: "I cannot move while the camera focuses on the Ndesu"),
// nor on the truck in its later kneels (its damage / plaga actions 0x17-0x1C) once the first one is over.
using MotionCameraFn = void(__fastcall*)(void* unit, void* edx);
MotionCameraFn g_motionCamera = nullptr;
std::atomic<uintptr_t> g_kneelBody{ 0 };  // NdesuKneelWatch's Ndesu
// Player 1 climbing on its plaga (ClimbTick): his RE4 Remake motions' own camera not run either (user, 2026-11-22: no prompt on its back -
// the trainer's HUD hidden while that animation camera ran - and the Ndesu left on the ground: its plaga's ground time held again and again
// while an animation camera runs, HoldPlagaDown).
std::atomic<bool> g_climbCameraOff{ false };
std::atomic<bool> g_kneelOnFoot{ false };

void __fastcall HookMotionCamera(void* unit, void* edx) {
    const uintptr_t self = reinterpret_cast<uintptr_t>(unit);
    if (self && g_climbCameraOff.load(std::memory_order_relaxed) && self == actors::Player(0)) {
        static bool told = false;
        if (!told) LOG("ndesu climb: player 1's motion camera not run");
        told = true;
        return;
    }
    if (self && self == g_kneelBody.load(std::memory_order_relaxed) && g_kneelSkip.load(std::memory_order_relaxed)) {
        uint32_t action = 0;
        const bool kneeling = mem::Read(self + 0x10E0, action) && action >= 0x17 && action <= 0x1C;
        if (g_kneelOnFoot.load(std::memory_order_relaxed) || kneeling) {
            uintptr_t handle = 0;
            static uintptr_t told = 0;
            if (mem::Read(self + 0x107C, handle) && !handle && told != (self ^ action)) {
                told = self ^ action;
                LOG("ndesu camera: its motion's camera not run (its action %X)", action);
            }
            return;
        }
    }
    g_motionCamera(unit, edx);
}

bool EnsureMotionCameraHook() {
    if (g_motionCamera) return true;
    uint8_t* const target = mem::Rva(0x756310);
    static constexpr uint8_t kExpected[] = { 0x83, 0xEC, 0x08, 0x56, 0x8B, 0xF1, 0x80, 0xBE, 0xC0, 0x10, 0x00, 0x00, 0x00 };
    if (!mem::IsGameCode(target, sizeof(kExpected)) || std::memcmp(target, kExpected, sizeof(kExpected)) != 0) {
        LOG("ndesu camera: unexpected bytes at the motion camera %s", mem::Hex(target, sizeof(kExpected)).c_str());
        return false;
    }
    void* original = nullptr;
    const MH_STATUS created = MH_CreateHook(target, reinterpret_cast<void*>(&HookMotionCamera), &original);
    if ((created != MH_OK && created != MH_ERROR_ALREADY_CREATED) || MH_EnableHook(target) != MH_OK) return false;
    g_motionCamera = reinterpret_cast<MotionCameraFn>(original);
    LOG("ndesu camera: motion camera hook installed at %p", target);
    return true;
}

bool EnsureKneelCutsceneHook() {
    EnsureCameraStartHook();
    EnsureMotionCameraHook();
    if (g_kneelCutscene) return true;
    uint8_t* const target = mem::Rva(0x4E4880);
    static constexpr uint8_t kExpected[] = { 0x53, 0x8B, 0x5C, 0x24, 0x08, 0x84, 0xDB, 0x55, 0x8B, 0xE9 };
    if (!mem::IsGameCode(target, sizeof(kExpected)) || std::memcmp(target, kExpected, sizeof(kExpected)) != 0) {
        LOG("ndesu driver: unexpected bytes at its kneel's cutscene %s", mem::Hex(target, sizeof(kExpected)).c_str());
        return false;
    }
    void* original = nullptr;
    const MH_STATUS created = MH_CreateHook(target, reinterpret_cast<void*>(&HookKneelCutscene), &original);
    if ((created != MH_OK && created != MH_ERROR_ALREADY_CREATED) || MH_EnableHook(target) != MH_OK) return false;
    g_kneelCutscene = reinterpret_cast<KneelCutsceneFn>(original);
    LOG("ndesu driver: kneel cutscene hook installed at %p", target);
    return true;
}

// Research (2026-11-22, RE4 Remake's Gigante attacks on the Ndesu: an imported motion has no events, so its blows must arm the Ndesu's
// own attack shapes themselves): SetAttackShape VA 0xC442D0 (thiscall on the shape list: index, on, attack param id, mask; ret 0x10;
// MODLOG "The writer of +0xBD") logged for the Ndesu's list (unit +0x1290) when a shape goes on or off, with its action and layer 0's
// frame. Its attack shapes (research/ndesu/attack_shapes.py): 15 / 17 the left shin / foot (the kick), 16 / 18 the right ones, 20-22 the
// right upper arm / forearm / hand, 23-25 the left ones, 26 the head (radius 150), 27 a 200 cm one without a bone.
using SetShapeFn = void(__fastcall*)(void* list, void* edx, uint32_t index, uint32_t on, uint32_t id, uint32_t mask);
SetShapeFn g_setShape = nullptr;
std::atomic<uintptr_t> g_shapeBody{ 0 };
uint64_t g_shapeOn = 0;  // the Ndesu's shapes on, as last logged (game thread); the game turns them off elsewhere (never logged here):
uint32_t g_shapeAction = 0xFFFFFFFF;  // so the record starts again with each of its actions

void __fastcall HookSetShape(void* list, void* edx, uint32_t index, uint32_t on, uint32_t id, uint32_t mask) {
    const uintptr_t body = g_shapeBody.load(std::memory_order_relaxed);
    if (body && reinterpret_cast<uintptr_t>(list) == body + 0x1290 && index < 64) {
        uint32_t action = 0;
        mem::Read(body + 0x10E0, action);
        if (action != g_shapeAction) {
            g_shapeAction = action;
            g_shapeOn = 0;
        }
        const bool isOn = (on & 0xFF) != 0;
        if (isOn != ((g_shapeOn >> index) & 1)) {
            g_shapeOn ^= 1ull << index;
            float frame = 0.0f;
            uint16_t motion = 0;
            mem::Read(body + 0x380 + 0x18, frame);
            mem::Read(body + 0x380 + 4, motion);
            LOG("ndesu shapes: action %X motion %X frame %.0f: shape %u %s (attack id %08X, mask %08X)", action, motion, frame, index,
                isOn ? "on" : "off", id, mask);
        }
    }
    g_setShape(list, edx, index, on, id, mask);
}

bool EnsureSetShapeHook() {
    if (g_setShape) return true;
    uint8_t* const target = mem::Rva(0x8442D0);
    static constexpr uint8_t kExpected[] = { 0x57, 0x8B, 0xF9, 0x8B, 0x47, 0x04, 0x85, 0xC0 };
    if (!mem::IsGameCode(target, sizeof(kExpected)) || std::memcmp(target, kExpected, sizeof(kExpected)) != 0) {
        LOG("ndesu shapes: unexpected bytes at SetAttackShape %s", mem::Hex(target, sizeof(kExpected)).c_str());
        return false;
    }
    void* original = nullptr;
    const MH_STATUS created = MH_CreateHook(target, reinterpret_cast<void*>(&HookSetShape), &original);
    if ((created != MH_OK && created != MH_ERROR_ALREADY_CREATED) || MH_EnableHook(target) != MH_OK) return false;
    g_setShape = reinterpret_cast<SetShapeFn>(original);
    LOG("ndesu shapes: SetAttackShape hook installed at %p", target);
    return true;
}

// Research (user, 2026-11-21: "make it play its kick but with the RE4 Gigante's kick animation" - which of its attacks is the kick):
// Diagnostic "Test : le Ndesu enchaîne ses autres attaques", its attacks in turn instead of the slam, each shown on screen.
// Its kick is B (user: "the kick is the first of the three it played"; it touches Chris and goes through him without damage): kick only.
constexpr uint32_t kCycle[] = { 0xB };
std::atomic<bool> g_cycleOn{ false };
// "Combat du Ndesu à pied : vitesse du Ndesu" (user, 2026-11-21: "speed its animations up on foot too: with all my moves it is too easy
// to avoid"): its frame time (moves, motions, thinking) multiplied while the players fight on foot, 0 = off.
std::atomic<float> g_speed{ 0.0f };
uintptr_t g_boosted = 0;   // the body given that speed (game thread)
float g_boostedBy = 0.0f;
std::atomic<int> g_cycleAsked{ 0 };  // (sequence << 8) | its action, for the render thread's toast

// RE4 Remake's El Gigante attacks on the Ndesu (user, 2026-11-22: "the Gigante's moves will make the real balance: strikes that punish
// when glued to it, strikes going out behind it without turning slowly, the hands' sweeps ending in a grab, and a front strike for RE5's
// swing that never hits on foot"). DataDir\motions\re4r_gigante.lmt (tools/make_gigante.py: tools/re4r_to_lmt.py --rig giant from
// chf4_attack with the Ndesu's own hands; research/re4r_anims/gigante_survey.py measured each one's hands and feet; RE4 Remake's Gigante has
// no kick: its feet never rise 40 cm). Played as its slam D (each of its actions ends with its motion, +0x388 bit 2): the slam's first layer
// 0 motion becomes ours (the actor SetMotion hook, swaps.cpp), its later ones dropped while ours plays. Its blows are the slam's own: the
// Ndesu's actions arm their attack shapes and deal their damage from their motion's events (block 0 bit 24, research/re4r_anims/
// ndesu_events.py; the slam arms both arms 20-25 with its attack data 0x000F0004, the swing only the right one), so make_gigante.py writes
// that bit over each move's blows (and the swing's whoosh before them). Arming the shapes from here (SetAttackShape every frame, tried
// 2026-11-22) armed them (+0xBE) but never dealt damage (user: "nothing does damage").
constexpr uint32_t kGigaCarrier = kSlam;
struct GigaMove {
    uint16_t slot;        // in re4r_gigante.lmt
    uint16_t frames;
    const char* name;     // the test cycle's toast
    int16_t blows[2][2];  // its first blows' frames as tools/make_gigante.py wrote them (the research log below), -1 none
    bool head = false;    // its head's attack shape armed too in its blows (shape 26, bones 4-4)
    int8_t next = -1;     // the move chained to it (ChainTick): a few frames before its end, at cutAt, or when its loop ends
    int16_t cutAt = -1;   // the frame its next one starts (-1: its end)
    bool loop = false;    // a looping motion (its slam never ends by itself): ended near the player (loopNear) or after loopMs
    int16_t loopNear = 0;
    uint16_t loopMs = 0;
    int16_t catchFrom = -1, catchTo = -1;  // its hands catching player 1 in these frames start the grab (kGrabReach)
};
// RE4 Remake's chf0 Gigante (the one the user fights; captured live 2026-11-22, MODLOG "RE4 Remake's El Gigante captured live"), its
// moves as the user named them; the index is its slot in re4r_gigante.lmt (tools/make_gigante.py MOVES).
constexpr GigaMove kGiga[] = {
    { 0, 388, "coup de pied (kick up B)", { { 42, 62 }, { -1, -1 } } },
    { 1, 388, "coup de pied (kick up A)", { { 42, 62 }, { -1, -1 } } },
    { 2, 339, "piétinement devant (stamp F B)", { { 54, 68 }, { -1, -1 } } },
    { 3, 339, "piétinement devant (stamp F A)", { { 54, 68 }, { -1, -1 } } },
    { 4, 379, "piétinement à gauche 45° (stamp L45)", { { 64, 76 }, { -1, -1 } } },
    { 5, 319, "piétinement à droite 45° (stamp R45)", { { 64, 78 }, { -1, -1 } } },
    { 6, 379, "piétinement à gauche 90° (stamp L90)", { { 72, 84 }, { -1, -1 } } },
    { 7, 329, "piétinement à droite 90° (stamp R90)", { { 70, 84 }, { -1, -1 } } },
    { 8, 497, "charge + coup de pied (strike_medium kick up)", { { 148, 196 }, { 220, 238 } } },
    { 9, 395, "direct du gauche (left straight)", { { 108, 126 }, { -1, -1 } } },
    { 10, 421, "charge + smash à une main (strike_medium F)", { { 162, 190 }, { -1, -1 } } },
    // The one-hand smash, its same-hand backhand chained at its frame 140 as the game does (user, 2026-11-22: "a combo not seen before").
    { 11, 316, "smash à une main (strike_near F)", { { 78, 100 }, { -1, -1 } }, false, 40, 140 },
    { 12, 266, "gifle (armR A)", { { 42, 64 }, { -1, -1 } } },
    { 13, 266, "crochet (armR B)", { { 42, 64 }, { -1, -1 } } },
    // The slam (user: "much faster, replaces the native"), its two-hand backhand chained at its frame 140 as the game does.
    { 14, 531, "slam (armLR)", { { 34, 48 }, { 76, 96 } }, false, 15, 140 },
    { 15, 291, "revers à deux mains (après le slam)", { { 60, 78 }, { -1, -1 } } },
    { 16, 701, "combo smashs (three slow)", { { 72, 92 }, { 154, 168 } } },
    { 17, 657, "combo gifles + smash (six slow)", { { 72, 96 }, { 122, 164 } } },
    { 18, 301, "revers derrière à gauche (backhand L90)", { { 64, 86 }, { -1, -1 } } },
    { 19, 311, "revers derrière à droite (backhand R90)", { { 74, 98 }, { -1, -1 } } },
    { 20, 228, "demi-tour frappé à gauche (turn attack B L180)", { { 66, 94 }, { -1, -1 } } },
    { 21, 228, "demi-tour frappé à droite (turn attack B R180)", { { 64, 88 }, { -1, -1 } } },
    // The big jump and its slam (start, air, landing).
    { 22, 145, "grand saut : élan", { { -1, -1 }, { -1, -1 } }, false, 23 },
    { 23, 107, "grand saut : en l'air", { { -1, -1 }, { -1, -1 } }, false, 24 },
    { 24, 381, "grand saut : slam", { { 0, 24 }, { -1, -1 } } },
    // Its charge (user: "faster, replaces the native"): start, run (loops, its head armed: the body's impact), end.
    { 25, 185, "charge : départ", { { -1, -1 }, { -1, -1 } }, false, 26 },
    { 26, 84, "charge : course", { { 0, 83 }, { -1, -1 } }, true, 27, -1, true, 300, 3000 },
    { 27, 301, "charge : fin", { { -1, -1 }, { -1, -1 } } },
    // Its hands' sweeps from afar, walking: start, loop, end; their catch starts the grab.
    { 28, 283, "balayages : départ (hold_far walk)", { { -1, -1 }, { -1, -1 } }, false, 29, -1, false, 0, 0, 150, 283 },
    { 29, 301, "balayages (hold_far walk loop)", { { -1, -1 }, { -1, -1 } }, false, 30, -1, true, 350, 8000, 0, 301 },
    { 30, 445, "balayages : fin (hold_far walk)", { { -1, -1 }, { -1, -1 } }, false, -1, -1, false, 0, 0, 0, 40 },
    { 31, 360, "balayage en marchant à gauche (hold_walk FL)", { { -1, -1 }, { -1, -1 } }, false, -1, -1, false, 0, 0, 60, 110 },
    { 32, 360, "balayage en marchant à droite (hold_walk FR)", { { -1, -1 }, { -1, -1 } }, false, -1, -1, false, 0, 0, 60, 110 },
    { 33, 281, "saisie devant (hold_near F)", { { -1, -1 }, { -1, -1 } }, false, -1, -1, false, 0, 0, 40, 70 },
    { 34, 286, "saisie derrière à gauche (hold_near B L180)", { { -1, -1 }, { -1, -1 } }, false, -1, -1, false, 0, 0, 30, 75 },
    { 35, 269, "saisie derrière à droite (hold_near B R180)", { { -1, -1 }, { -1, -1 } }, false, -1, -1, false, 0, 0, 20, 70 },
    // Its side of the grab (StartGrabStage; chf0_grapple_0th_com, Chris's chf0_jack_pl_0th_com): never in the test cycle.
    { 36, 909, "saisie : tenu (hold_F_start)", { { -1, -1 }, { -1, -1 } } },
    { 37, 490, "saisie : débattement (hold_escape)", { { -1, -1 }, { -1, -1 } } },
    { 38, 471, "saisie : couteau (hold_escape)", { { -1, -1 }, { -1, -1 } } },
    { 39, 918, "saisie : dévoré (hold_dead)", { { -1, -1 }, { -1, -1 } } },
    { 40, 306, "revers après le smash à une main (cancel attack R)", { { 64, 92 }, { -1, -1 } } },
    // Its grab by the left hand (RE4 Remake's mirror hold, the others mirrored: tools/make_gigante.py 41-44; Chris's re4r_leon_grab_moves
    // 32-35), the same stages.
    { 41, 909, "saisie main gauche : tenu (hold_F_start_Mirror)", { { -1, -1 }, { -1, -1 } } },
    { 42, 490, "saisie main gauche : débattement (hold_escape)", { { -1, -1 }, { -1, -1 } } },
    { 43, 471, "saisie main gauche : couteau (hold_escape)", { { -1, -1 }, { -1, -1 } } },
    { 44, 918, "saisie main gauche : dévoré (hold_dead)", { { -1, -1 }, { -1, -1 } } },
    // The climb on its plaga while it kneels (ClimbTick; RE4 Remake's chf0_grapple parasite_attack, Chris's re4r_ndesu_climb.lmt): never in
    // the test cycle.
    { 45, 363, "escalade : montée de face (0500)", { { -1, -1 }, { -1, -1 } } },
    { 46, 363, "escalade : montée de dos (0501)", { { -1, -1 }, { -1, -1 } } },
    { 47, 363, "escalade : montée par sa gauche (0502)", { { -1, -1 }, { -1, -1 } } },
    { 48, 363, "escalade : montée par sa droite (0503)", { { -1, -1 }, { -1, -1 } } },
    { 49, 71, "escalade : sur son dos (0505)", { { -1, -1 }, { -1, -1 } } },
    { 50, 326, "escalade : coup de couteau (0506)", { { -1, -1 }, { -1, -1 } } },
    { 51, 326, "escalade : coup de couteau (0507)", { { -1, -1 }, { -1, -1 } } },
    { 52, 326, "escalade : coup de couteau (0508)", { { -1, -1 }, { -1, -1 } } },
    { 53, 601, "escalade : descente (0510)", { { -1, -1 }, { -1, -1 } } },
    // RESIDENT EVIL 4 (2005)'s own Gigante (user, 2026-11-23: "convert every animation captured in this fight, sped up x1.3 except the knife
    // escape and the catch on its back"): tools/re4_giant.py, em71's motions on the Ndesu 1:1 (its skeleton IS the Gigante's), their blows
    // from its hands' / feet's fastest frames (a foot only 1 m up: a kick, not a step). The names from research/re4_anims/em71_survey.py
    // and the captures (MODLOG "RE4 (2005) El Gigante captured live").
    { 54, 185, "crochet en se retournant (RE4)", { { 61, 90 }, { -1, -1 } } },
    { 55, 185, "crochet court en se retournant (RE4)", { { 61, 91 }, { -1, -1 } } },
    { 56, 170, "coup de pied droit (RE4)", { { 22, 37 }, { -1, -1 } } },
    { 57, 170, "coup de pied gauche (RE4)", { { 22, 37 }, { -1, -1 } } },
    { 58, 177, "pas et coup de pied (RE4)", { { 40, 56 }, { -1, -1 } } },
    { 59, 177, "coup de pied en tournant à droite (RE4)", { { 40, 56 }, { -1, -1 } } },
    { 60, 177, "coup de pied en tournant à gauche (RE4)", { { 40, 56 }, { -1, -1 } } },
    { 61, 274, "écrasement (RE4)", { { 70, 86 }, { -1, -1 } } },
    { 62, 257, "écrasement en avançant (RE4)", { { 53, 69 }, { -1, -1 } } },
    { 63, 385, "slam à deux mains (RE4)", { { 36, 48 }, { 101, 118 } } },
    { 64, 170, "frappe à deux mains (RE4)", { { 95, 133 }, { -1, -1 } } },
    // Its grab (not wired yet: the remake's is played), the catch on its back (the climb's wrong button: ClimbThrow), its pole.
    { 65, 185, "saisie devant (RE4)", { { -1, -1 }, { -1, -1 } } },
    { 66, 185, "saisie derrière (RE4)", { { -1, -1 }, { -1, -1 } } },
    { 67, 339, "saisie : tenu (RE4)", { { -1, -1 }, { -1, -1 } } },
    { 68, 347, "saisie : couteau (RE4)", { { -1, -1 }, { -1, -1 } } },
    { 69, 262, "saisie : dévoré (RE4)", { { -1, -1 }, { -1, -1 } } },
    { 70, 387, "escalade : attrapé sur son dos et projeté (RE4)", { { -1, -1 }, { -1, -1 } } },
    { 71, 254, "revers avec son poteau (l'arbre de RE4)", { { 74, 99 }, { 173, 195 } } },
    { 72, 108, "poteau lancé (l'arbre de RE4)", { { -1, -1 }, { -1, -1 } } },
};
constexpr int kGigaCount = static_cast<int>(sizeof(kGiga) / sizeof(kGiga[0]));
constexpr int kGigaGrabFirst = 36, kGigaGrabMirrorFirst = 41;  // its grab's stages by the right hand / by the left
constexpr int kGigaThrow = 70, kGigaRise = 64, kGigaPoleBackhand = 71;  // RE4 (2005): the catch on its back, its stand after it, its pole
static_assert(kGigaCount == 73 && kGiga[53].slot == 53 && kGiga[kGigaGrabFirst].slot == 36 && kGiga[40].slot == 40 && kGiga[kGigaGrabMirrorFirst].slot == 41 &&
              kGiga[44].slot == 44 && kGiga[kGigaThrow].slot == 70 && kGiga[kGigaRise].slot == 64 && kGiga[kGigaPoleBackhand].slot == 71 &&
              kGiga[72].slot == 72);
// RE4's kicks played as its own kick B (user, 2026-11-23: "RE4's rising kick does no damage"): its slam D arms only its arms' shapes (20-25,
// attack 000F0004) at its motion's blow event, its kick B its left shin and foot (15 / 17, attack 000F0000) at the same event (block 0 bit
// 24: its own kick 0x15 at frames 113-124). A right foot's kick: those two shapes put on its right leg while it plays (KickOnRightLeg).
// The remake's kicks and stamps too (user, 2026-11-24: "a kick of the Ndesu just went through me without touching me" - its kick up B as
// its slam): the striking foot measured on re4r_gigante.lmt's foot targets in their blow windows - left 0 (kick up B), 3, 4, 6; right 1
// (kick up A), 2, 5, 7 (2.3-3.2 m up).
constexpr int8_t kGigaKicks[] = { 0, 1, 2, 3, 4, 5, 6, 7, 56, 57, 58, 59, 60 };
constexpr int8_t kGigaRightKicks[] = { 1, 2, 5, 7, 56 };
uint32_t CarrierOf(int k) {
    for (const int8_t x : kGigaKicks)
        if (x == k) return kKick;
    return kGigaCarrier;
}
bool RightKick(int k) {
    for (const int8_t x : kGigaRightKicks)
        if (x == k) return true;
    return false;
}
// "Combat du Ndesu : vitesse des attaques de RE4" (user, 2026-11-23: "RE4's attacks look so slow next to RE4 Remake's" - a slider, x1.3 by
// default, over their conversion's own x1.3): its layer 0's speed while one of RE4 (2005)'s attacks plays (kGiga 54-64, and its tree
// backhand as its pole swing), not its grab nor the catch on its back. Their blows are their motion's events: they follow.
std::atomic<float> g_re4AttackSpeed{ 1.3f };
bool Re4Attack(int k) { return k >= 54 && k <= 64; }
bool g_re4Fast = false;  // its layer 0 sped up by it (game thread): given back when the move ends
// The remake's charge carried by its own Tackle E (user, 2026-11-23: "the Ndesu's charge does not seem to do damage, which zone is on?" -
// played as its slam D, only its arms are armed and the head armed here passes over Chris; the slam also ended at its run's first loop):
// the Tackle's own phases, run timer, wall stop and attack shapes (its run loop 0x33 arms them all along, block 0 bit 24 - the remake's
// run kGiga 26 carries that bit over its 84 frames), each of its motions given the remake's: its wind-up 0x42 -> the start (25), its run
// start 0x32 and loop 0x33 -> the run (26, a loop: its end flag at each loop ends phase 1), its brake 0x34 -> the end (27).
std::atomic<uintptr_t> g_tackleSwapBody{ 0 };
uint32_t g_tackleOurs[3]{};
ULONGLONG g_tackleSwapAt = 0;
bool g_tackleSeen = false;
std::atomic<uintptr_t> g_poleSwapBody{ 0 };  // its next PoleAtk's layer 0 motion becomes RE4's tree backhand (NdesuGiganteMotion), once
std::atomic<uint32_t> g_poleSwapMotion{ 0 };
std::atomic<ULONGLONG> g_poleSwapAt{ 0 };
// The test cycle: every move that starts by itself (the chains' later parts and the grab's out), the far ones from afar (kFar).
// The charges' combos (8 charge + kick, 10 charge + smash) are not in it: from afar only (kFar; user, 2026-11-22: "it played its
// charge + kick while I stood beside it: it ran past me; near it, no charge + something"). RE4 (2005)'s attacks among them (2026-11-23).
constexpr int8_t kCycleMoves[] = { 0, 1, 2, 3, 4, 5, 6, 7, 9, 11, 12, 13, 14, 16, 17, 18, 19, 20, 21, 33, 34, 35, 22, 31, 32,
                                   56, 61, 54, 57, 63, 59, 58, 64, 55, 60, 62 };
constexpr int kGigaCycleCount = static_cast<int>(sizeof(kCycleMoves));
constexpr int kGigaCharge = 25, kGigaSweeps = 28;
// How far a move carries it before its blow (its root's travel at its first blow, re4r_gigante.lmt, 2026-11-22): the player must stand at
// least this far (cm) - nearer it runs past him - and, for the far moves, at most `farthest`.
struct GigaRange { int8_t move; int16_t nearest, farthest; };
constexpr GigaRange kGigaRanges[] = {
    { 9, 300, 0 },      // left straight: 3.7 m forward at its blow
    { 16, 300, 0 },     // the smashes' combo: 3.7 m at its first
    { 10, 650, 1100 },  // charge + one-hand smash: 6.8-7.9 m at its blow
    { 8, 750, 1300 },   // charge + kick: 5.8-8.8 m at its blows
    { 58, 230, 0 },     // RE4's step and kick: 2.3 m forward
    { 62, 270, 0 },     // RE4's crush walking: 2.7 m forward
};
bool GigaInRange(int k, float distance) {
    for (const GigaRange& r : kGigaRanges)
        if (r.move == k) return distance >= r.nearest && (r.farthest <= 0 || distance <= r.farthest);
    return true;
}
// Its moves at a side or behind, each only with the player there (user, 2026-11-22: "the grabs and backhands behind seem to come out at
// random: only when I am behind the Gigante"); the others only in front. Degrees off its facing, positive = its left (its right hand,
// joint 10, read at -58 degrees, 2026-11-22).
struct GigaSide { int8_t move; int16_t from, to; };
constexpr GigaSide kGigaSides[] = {
    { 4, 20, 75 },     { 5, -75, -20 },     // stamps at 45 degrees
    { 6, 55, 125 },    { 7, -125, -55 },    // stamps at 90 degrees
    { 18, 60, 160 },   { 19, -160, -60 },   // backhands behind at a side
    { 20, 120, 180 },  { 21, -180, -120 },  // turn attacks
    { 34, 120, 180 },  { 35, -180, -120 },  // grabs behind
    // RE4 (2005): its hooks turn 180 degrees by its left (its yaw +16, +94, +180), its turning kicks 90 degrees to their side.
    { 54, 120, 180 },  { 55, 120, 180 },
    { 59, -125, -55 }, { 60, 55, 125 },
};
constexpr float kGigaFront = 40.0f;
bool GigaSideOk(int k, float off) {
    for (const GigaSide& s : kGigaSides)
        if (s.move == k) return off >= s.from && off <= s.to;
    return std::fabs(off) <= kGigaFront;
}
// From afar, drawn by weight among the moves whose range holds the player (user, 2026-11-22: "it only spams the sweeps' grab for 5
// minutes", then "the hands' sweep to catch is the one I get most from afar, not balanced at all with the others: vary between the charge
// + slam, the charge + kick, the charge, the slams' combo..." - the sweeps had no range: alone between 5 and 6.5 m). The last one drawn
// halved. Its errands (the rock, the pole) too: user, 2026-11-22, "it never plays its rock dug from the ground nor the pole torn out any
// more: put them back in the mix" (this driver's walk replaced its own Moves to them).
struct FarMove {
    int8_t giga;                // kGiga index (the Gigante test), -1 a native errand
    uint32_t native;            // its errand's Move
    int16_t nearest, farthest;  // cm
    int8_t weight;
};
constexpr FarMove kFar[] = {
    { 28, 0, 500, 900, 12 },          // the hands' sweeps walking to the player (their catch: the grab)
    { 10, 0, 650, 1100, 18 },         // charge + one-hand smash
    { 8, 0, 750, 1300, 18 },          // charge + kick
    { 25, 0, 700, 2500, 16 },         // its charge (chf0)
    { 16, 0, 500, 760, 14 },          // the smashes' combo (3.7 m forward at its first)
    { 9, 0, 500, 650, 8 },            // left straight (3.7 m forward at its blow)
    // Its errands from 14 m only (user, 2026-11-23: "it never picked up a pole in all my fights on foot"): asked at 10.2-11.6 m its own Move
    // gave up after 0.7 s every time (back to a wait or a turn: the rock twice, the pole once), asked at 15.6 m it reached its rock.
    { -1, kRockMove, 1400, 4000, 7 },  // fetch a rock (its own Move 5 -> Pickup 14)
    { -1, kPoleMove, 900, 4000, 9 },   // tear a pole out: walked to it by this driver, then its Pillar 16 (FindPole)
};
constexpr int kFarCount = static_cast<int>(sizeof(kFar) / sizeof(kFar[0]));
struct Giga {
    uintptr_t body = 0;
    int pending = -1, playing = -1;  // the kGiga move asked / playing, -1 none
    uint32_t motion = 0;             // ours, (bank << 8) | slot of its lists
    ULONGLONG askedAt = 0, startedAt = 0;
    bool asking = false;             // inside its RequestAction (its init may ask its motion at once)
    bool sawOurs = false;            // its layer 0 seen playing ours (logged once)
    float lastFrame = 0.0f;
    // Research (user, 2026-11-22: "some blows hit, most do not"): where it started and faced, player 1's distance then; per blow the
    // nearest its hands (joints 10 / 16) came to player 1's chest, and where that hand was (forward / aside from its start, height).
    float from[3]{}, facing = 0.0f, startDistance = 0.0f;
    int blow = -1;
    float nearest = 1e9f, nearestFrame = 0.0f, handForward = 0.0f, handAside = 0.0f, handUp = 0.0f;
    int nearestHand = 0;
    bool headArmed = false;
    bool handsArmed = false;          // its hands armed for a catch (the perfect dodge and the parries see it)
    bool catchRefusedLogged = false;  // its catch refused this move (logged once)
    float frame = 0.0f;           // its layer 0's frame this tick (GigaTick)
    bool aimHeld = false;         // striking: its steering held straight ahead (GigaStriking)
    float aimPoint[3]{};
};
Giga g_giga;  // game thread

// Its aim while a Gigante move strikes (user, 2026-11-22: "stay locked on the player while it prepares, but once it launches its attack it
// strikes where it prepared; the charges that prepare a strike stay locked; in combos it locks again between the blows, then unlocks"): from
// kLaunchLead frames before each blow (or catch) window to its end; the jump in the air and its landing, the charge's run after its first
// steps (0.5 s) and its end. The sweeps' loop walks to the player: locked.
constexpr float kLaunchLead = 24.0f;
bool GigaStriking(int k, float frame, ULONGLONG playedMs) {
    const GigaMove& m = kGiga[k];
    // The jump from its run-up on (user, 2026-11-23: "it must jump where it planned: it makes no sense that it corrects itself in the air"),
    // in the air, the charge's end (its brake).
    if (m.slot == 22 || m.slot == 23 || m.slot == 27) return true;
    if (m.slot == 26) return playedMs > 500;                  // the charge's run: its first steps locked
    if (m.slot == 29) return false;                           // the sweeps' loop: walking to the player
    for (const GigaSide& s : kGigaSides)                      // a side's or behind move: its own turn, never steered to the player
        if (s.move == k) return true;
    for (const auto& b : m.blows)
        if (b[0] >= 0 && frame >= b[0] - kLaunchLead && frame <= b[1]) return true;
    return m.catchFrom >= 0 && frame >= m.catchFrom - kLaunchLead && frame <= m.catchTo;
}
std::atomic<bool> g_gigaCycle{ false };
std::atomic<int> g_gigaShown{ 0 };  // (sequence << 8) | kGiga index, for the render thread's toast
int g_gigaNext = 0;

// One of its Gigante moves (kGiga index) asked as its slam, ours replacing the slam's motion (NdesuGiganteMotion).
bool PlayGiga(uintptr_t body, int k, ULONGLONG now) {
    const uint32_t motion = GiganteMotion(body, kGiga[k].slot);
    if (!motion || !EnsureSetMotionHook()) return false;
    g_giga.body = body;
    g_giga.motion = motion;
    g_giga.pending = k;
    g_giga.askedAt = now;
    g_giga.sawOurs = false;
    g_giga.catchRefusedLogged = false;
    g_giga.asking = true;
    const uint32_t carrier = CarrierOf(k);
    const bool ok = Request(body, carrier);
    g_giga.asking = false;
    if (!ok) g_giga.pending = -1;
    // The driver's own: never cut as an attack of its own (user, 2026-11-22: the sweeps' loop and the grab's escape never started - asked
    // more than 2.5 s after the driver's last ask, the slam was taken for its own attack at the truck and cut).
    g.asked = carrier;
    g.askedAt = now;
    return ok;
}

// Its grab (user, 2026-11-22: "a series of hand sweeps ending in a grab and a synchronised animation where it tries to eat Leon"): its
// hold_start's hand catching player 1 (a hit of its own during that move) starts RE4 Remake's pair - its side (chf4_grapple) as its slam,
// Chris's (chf4_jack_pl, lifted at its size: wesker_moves.cpp "melee.ndesu_grab_*") - and holds his hips under its right hand (joint 10)
// every frame while held (its arms are not the Gigante's). Stages: 0 held, 1 the struggle's escape, 2 the knife's, 3 eaten.
// First version (2026-11-22): held, then the struggle's escape at once (the prompts next).
struct Grab {
    int stage = -1;  // -1 none
    uintptr_t body = 0;
    ULONGLONG since = 0;
    bool started = false;  // its side of the stage seen playing
    float safe[3]{};       // player 1's place when caught (put back if his place goes wrong)
    ULONGLONG drainAt = 0;  // the hold's damage, by steps
    bool nanTold = false;
    float gauge = 0.0f;     // the struggle (0..1)
    ULONGLONG lastTick = 0;
    ULONGLONG placeLogAt = 0;  // research: player 1's place against its hand, twice a second
    bool killed = false;       // eaten: his death asked
    uint32_t p1Action = 0xFFFFFFFF;  // research: his action changes while held
    int hand = -1;             // its joint holding him (10 its right hand, 16 its left)
    bool mirror = false;       // caught by its left hand: the mirrored stages (kGigaGrabMirrorFirst, Chris's "..._m")
    bool locked = false;       // held on its hand without collision (HoldHipsOnHand): settled inside the arena when it ends (SettleGrab)
    int stabs = 0;             // the knife escape's stabs sounded (kKnifeStabFrames)
};
// Only the hold mirrored after a left hand's catch (user, 2026-11-22: "the escape and the knife need no mirror: at the hold's end the
// Ndesu holds the character with both hands whichever side"; "only the grab's movement until Chris settles in the middle").
bool GrabMirrored(const struct Grab& gr, int stage) { return gr.mirror && stage == 0; }
int GrabSlot(const struct Grab& gr, int stage) { return (GrabMirrored(gr, stage) ? kGigaGrabMirrorFirst : kGigaGrabFirst) + stage; }
// The camera raised by his hips' height while held (user, 2026-11-22: "the camera must go up during the grab: he is out of the picture"),
// cm; set on the game thread, eased and applied on the render thread (GrabInputTick, camera.cpp SetCameraRaise).
std::atomic<float> g_grabCameraRaise{ 0.0f };
// The Ndesu holding player 1 (player.cpp: no push between them meanwhile), game thread.
std::atomic<uintptr_t> g_grabHolder{ 0 };
// The struggle (user, 2026-11-22: "a classic struggle and a knife prompt; eaten = dead at once"): kGrabPresses presses fill its gauge
// (falling back 0.12 a second, as the licker's), from kGrabPromptAfter ms of the hold (picked up first); the attack key with a usable knife
// is the knife's escape; the hold's end without either = eaten, then dead.
constexpr float kGrabPresses = 25.0f;
constexpr ULONGLONG kGrabPromptAfter = 1500;
// Its inputs read on the render thread (GrabInputTick, as the other grabs' escapes read them: read from the game thread at the grab's start,
// the game crashed in the trainer's exception handling, 2026-11-22), handed to the game thread's GrabTick.
std::atomic<bool> g_grabInputWanted{ false };
std::atomic<int> g_grabPressCount{ 0 }, g_grabKnifePress{ 0 };
std::atomic<bool> g_grabKnifeUsable{ false };
// "Combat du Ndesu : désaisie au couteau" (user, 2026-11-22: "an option of its own for the Ndesu's escape, to set the durability it costs"):
// on = its knife prompt, the slider = the knife's durability units taken (knife_icon.cpp KnifeWearUnits, with "Durabilité du couteau").
std::atomic<bool> g_ndesuKnifeOn{ true };
std::atomic<float> g_ndesuKnifeWear{ 20.0f };
std::atomic<bool> g_ndesuKnifeWearDue{ false };
// The hold's damage (user, 2026-11-22: "the grab hurts me as a blow and I am dying: it should hurt little by little, as a Majini's grab"):
// none at the catch (hold_start has no blow: its hand's nearness to player 1 starts the grab, GigaTick), then kGrabDrainShare of his maximum
// (P+0x1366) a second while held (60 of the game's 1000), never under 2: 1 health is the game's dying state (dying.cpp), its countdown at 0
// killed him at once on the ground in the hold (2026-11-22, "Chris plays his death on the ground", the user's maximum at 500).
constexpr float kGrabDrainShare = 0.06f;
constexpr int kGrabDrainPerSecond = 100;  // user, 2026-11-22: "100 a second instead of 60, else escaping without the knife is too easy"
constexpr int16_t kGrabFloor = 2;
// hold_start's catch: its hands within kGrabReach cm of player 1's chest in its frames kGrabFrom-kGrabTo.
constexpr float kGrabReach = 130.0f, kGrabFrom = 40.0f, kGrabTo = 62.0f;
Grab g_grab;  // game thread

// On foot by the truck (user, 2026-11-22: "against the truck an action prompt; pressing it puts us back on the turret"): within
// kRemountReach of player 1's place by the truck (where he was put off), the game's action button (button 0x0F: coop_solo.cpp).
constexpr float kRemountReach = 250.0f;
constexpr int kActionButton = 0x0F;
bool NearTruckToRemount() {
    const float d = ArenaRemountDistance();
    return d >= 0.0f && d <= kRemountReach && g_grab.stage < 0;
}
bool NearTruckToRemountOf(int who) {
    if (who == 0) return NearTruckToRemount();
    const float d = ArenaRemountDistanceOf(1);
    return d >= 0.0f && d <= kRemountReach;
}

void ShiftUnit(uintptr_t unit, float dx, float dz);  // below

// RE4 Remake's knife stab (user, 2026-11-24: "there is a sound at the escape but it does not sound like a stab - put RE4 Remake's stab
// sound"; the Ndesu's own 251 is not a flesh hit as the Majini's is): its knife hit Play_WP_KNIFE_CM_SE_ATK_HIT (ch_wp_knife_cm, the game
// draws one of its variants; wems 169978498 / 355607135 / 536982555 by tools/wwise_extract.py -> DataDir\sounds\re4r_knife_stab_1..3.wav),
// one at random each stab, never the same twice in a row.
wav::Sound g_stabSounds[3];
int g_stabLoaded = -1;  // -1 not tried yet, else how many loaded
bool PlayRe4rStab() {
    if (g_stabLoaded < 0) {
        g_stabLoaded = 0;
        for (int i = 0; i < 3; ++i) {
            std::string error;
            const std::wstring name = L"re4r_knife_stab_" + std::to_wstring(i + 1) + L".wav";
            if (g_stabSounds[i].Load(name.c_str(), 1.0f, error)) ++g_stabLoaded;
            else LOG("ndesu grab: RE4 Remake's stab sound %d: %s", i + 1, error.c_str());
        }
    }
    if (g_stabLoaded < 3) return false;
    static int last = -1;
    int k = static_cast<int>(GetTickCount64() % 3);
    if (k == last) k = (k + 1) % 3;
    last = k;
    g_stabSounds[k].Play();
    return true;
}

// `hand` (stage 0): the joint that caught him (10 right, 16 left; -1: the nearer to his chest).
void StartGrabStage(uintptr_t body, int stage, ULONGLONG now, int hand = -1) {
    if (stage == 0) {
        if (hand != 10 && hand != 16) {
            const uintptr_t p = actors::Player(0);
            float at[3]{}, r[3]{}, l[3]{};
            hand = 10;
            if (p && Place(p, at) && JointWorldById(body, 10, r) && JointWorldById(body, 16, l) &&
                std::hypot(l[0] - at[0], l[2] - at[2]) < std::hypot(r[0] - at[0], r[2] - at[2]))
                hand = 16;
        }
        g_grab.mirror = hand == 16;
        LOG("ndesu grab: caught by its %s hand: the %s grab", g_grab.mirror ? "left" : "right", g_grab.mirror ? "mirrored" : "right hand's");
    }
    g_grab.stage = stage;
    g_grab.body = body;
    g_grab.since = now;
    g_grab.started = false;
    g_grab.drainAt = now + 1000;
    g_grab.gauge = 0.0f;
    g_grab.lastTick = now;
    g_grab.placeLogAt = now;
    g_grab.killed = false;
    if (stage == 0) g_grab.hand = -1;  // a new grab: its holding hand found again
    g_grab.stabs = 0;
    g_grabHolder = body;
    EnsurePlayerContactHook();  // no push between them while it holds him (player.cpp, NdesuGrabHolder)
    // Player 1 put once where Leon stands against the Gigante at the pair's frame 0 (user, 2026-11-22: "move Chris, not the Ndesu: it has
    // its own place"; locked every frame he was put back 15 m away by something else - teleported): research/re4r_anims/gigante_grab_pair.py
    // on chf0, Leon's root (-0.48, 3.44) m in the Gigante's frame, at the Ndesu's size (218.86 cm a metre: his motion's height and travel at
    // that size too, tools/re4r_to_lmt.py --lift). Both sides then play from the same origin.
    if (stage == 0) {
        const uintptr_t p1 = actors::Player(0);
        float me[3]{}, at[3]{}, facing = 0.0f;
        if (p1 && Place(body, me) && Facing(body, facing) && Place(p1, at)) {
            std::memcpy(g_grab.safe, at, sizeof(at));
            // In RE4 Remake's metres, a metre = 100 cm here: the Ndesu's skeleton is the Gigante's world size (its hand holds Leon 2.8-3.5 m
            // up, 2.3-2.8 m in front: the converted hold measured, 2026-11-22); 218.86 is only its model's ratio to chf0's.
            const float kLeonX = (g_grab.mirror ? 0.48f : -0.48f) * 100.0f, kLeonZ = 3.44f * 100.0f;  // mirrored: the other side
            const float yaw = facing / 57.29578f;
            const float place[3] = { me[0] + kLeonX * std::cos(yaw) + kLeonZ * std::sin(yaw), at[1],
                                     me[2] - kLeonX * std::sin(yaw) + kLeonZ * std::cos(yaw) };
            if (std::isfinite(place[0]) && std::isfinite(place[2])) {
                // His place alone: the game's collision sweeps him there from where he was caught and stops him at the arena's walls
                // (2026-11-22: moved with his collision's last places, ShiftUnit, he went through its invisible wall and could not come
                // back - user). The push that put him far was the Ndesu's contact (none now while it holds him: player.cpp).
                mem::SafeWrite(reinterpret_cast<void*>(p1 + 0x30), place, sizeof(place));
                LOG("ndesu grab: player 1 put %.0f cm from where he was caught, on the pair's place (%.0f m in front of it, %.0f m aside; it "
                    "at (%.0f %.0f), facing %.0f)", std::hypot(place[0] - at[0], place[2] - at[2]), kLeonZ / 100.0f, kLeonX / 100.0f, me[0], me[2],
                    facing);
            }
        }
    }
    const bool ndesu = PlayGiga(body, GrabSlot(g_grab, stage), now);
    const bool chris = StartNdesuGrabMove(stage, body, GrabMirrored(g_grab, stage));
    LOG("ndesu grab: %s: its side %s, Chris's %s", kGiga[GrabSlot(g_grab, stage)].name, ndesu ? "asked" : "refused", chris ? "queued" : "refused");
}

// A unit moved by (dx, dz) with its terrain collision's last places (wesker_moves.cpp PlaceUnit: +0x1170 / +0x11D0).
void ShiftUnit(uintptr_t unit, float dx, float dz) {
    float at[3]{};
    if (!unit || !mem::SafeRead(reinterpret_cast<void*>(unit + 0x30), at, sizeof(at))) return;
    for (const uintptr_t field : { 0x1170u, 0x11D0u }) {
        float last[3]{};
        if (!mem::SafeRead(reinterpret_cast<void*>(unit + field), last, sizeof(last))) continue;
        last[0] += dx;
        last[2] += dz;
        mem::SafeWrite(reinterpret_cast<void*>(unit + field), last, sizeof(last));
    }
    at[0] += dx;
    at[2] += dz;
    mem::SafeWrite(reinterpret_cast<void*>(unit + 0x30), at, sizeof(at));
}


// Chris held on its hand (user, 2026-11-22: "Chris is still very far from the Gigante" - logged: his hips 4-5 m from its hand all along,
// its unit and his following their own root travels through the game's collision, drifting apart): each frame his hips put where Leon's are
// against the Gigante's right hand in RE4 Remake's pair (research: 0.48 m in front of it, 0.45 m towards its middle, the whole hold and the
// eaten; at its size), his unit moved by the difference (his place alone: the game's collision keeps him in the arena). Horizontal only:
// his motion lifts his hips to its hand's height. Returns his hips' height over his place (the camera's raise), -1 if not done.
// Frame by frame (user, 2026-11-22: "in the middle once the hold settles, but not with its hands while it lifts him"): the hips' offset
// from its right hand (joint 10 = the Gigante's R_Hand) at its side's frame, from RE4 Remake's pair (ndesu_grab_table.inc,
// tools/make_ndesu_grab_table.py; x its left, z its front, as the converted motions).
#include "features/ndesu_grab_table.inc"
float HoldHipsOnHand(Grab& gr, uintptr_t body, uintptr_t p1, int stage, float frame) {
    float me[3]{}, at[3]{}, hips[3]{}, facing = 0.0f;
    uintptr_t joints = 0;
    if (stage < 0 || stage > 3 || !Place(body, me) || !Facing(body, facing) || !Place(p1, at) || !mem::Read(p1 + 0x318, joints) ||
        !joints || !mem::SafeRead(reinterpret_cast<void*>(joints + 0x80), hips, sizeof(hips)))
        return -1.0f;
    const bool mirrored = GrabMirrored(gr, stage);  // its left hand, the table's x mirrored
    const int handJoint = mirrored ? 16 : 10;
    if (gr.hand != handJoint) {
        gr.hand = handJoint;
        LOG("ndesu grab: its %s hand (%d) holds him, his hips placed from it by RE4 Remake's pair, frame by frame",
            mirrored ? "left" : "right", gr.hand);
    }
    float hand[3]{};
    if (!JointWorldById(body, static_cast<uint8_t>(gr.hand), hand)) return -1.0f;
    const GrabTable& table = kGrabTables[stage];
    const float row = std::clamp(frame / kGrabTableStep, 0.0f, static_cast<float>(table.count - 1));
    const int r0 = static_cast<int>(row), r1 = std::min(r0 + 1, table.count - 1);
    const float t = row - static_cast<float>(r0);
    const float dx = (table.rows[r0][0] + (table.rows[r1][0] - table.rows[r0][0]) * t) * (mirrored ? -1.0f : 1.0f);
    const float dz = table.rows[r0][2] + (table.rows[r1][2] - table.rows[r0][2]) * t;
    const float yaw = facing / 57.29578f, fx = std::sin(yaw), fz = std::cos(yaw), sx = std::cos(yaw), sz = -std::sin(yaw);
    const float want[2] = { hand[0] + sx * dx + fx * dz, hand[2] + sz * dx + fz * dz };
    // His place set right under the wanted hips: his grab motions keep the hips over his place (their hips' track has no x / z: the travel is
    // the root's). Not "his place + (wanted - his hips)": the hips read are the last pose's, a frame behind his place - each frame's
    // correction added to the last one's and he ran away (2026-11-22: 83 m, 320 m, then 623 m from it, out of the map: "the camera shakes,
    // then goes into the scenery, I fell through the map").
    if (!std::isfinite(want[0]) || !std::isfinite(want[1]) || std::hypot(want[0] - me[0], want[1] - me[2]) > 2000.0f) return -1.0f;
    const float placed[3] = { want[0], at[1], want[1] };
    // With his collision's last places (no sweep): its arm going through the arena's invisible wall carries him along (user, 2026-11-22:
    // "near the edge Chris cannot follow its arm through an invisible wall"); SettleGrab brings him back inside when it lets him go.
    for (const uintptr_t field : { 0x30u, 0x1170u, 0x11D0u })
        mem::SafeWrite(reinterpret_cast<void*>(p1 + field), placed, sizeof(placed));
    gr.locked = true;
    return hips[1] - at[1];
}

// Let go of its hand's hold (an escape's drop, the grab's end): his collision's last places put where he was caught (inside the arena),
// his place left where he is - the game's sweep from there to his place stops him at the wall, inside (2026-11-22: moved without
// collision he once stayed out of the arena).
void SettleGrab(Grab& gr) {
    if (!gr.locked) return;
    gr.locked = false;
    const uintptr_t p1 = actors::Player(0);
    if (!p1 || !std::isfinite(gr.safe[0]) || !std::isfinite(gr.safe[2])) return;
    for (const uintptr_t field : { 0x1170u, 0x11D0u })
        mem::SafeWrite(reinterpret_cast<void*>(p1 + field), gr.safe, sizeof(gr.safe));
    LOG("ndesu grab: let go of its hand: his collision swept from where he was caught (%.0f %.0f)", gr.safe[0], gr.safe[2]);
}

// The grab over (an escape, or a stage never started): player 1 put back where he was caught if he is far from it (more than 25 m) or not
// finite - with his collision's last places, a place known inside the arena (2026-11-22: left 623 m away by the runaway hold, out of the
// map, he fell through it).
void EndGrabSafely(Grab& gr, uintptr_t body) {
    const uintptr_t p1 = actors::Player(0);
    float me[3]{}, at[3]{};
    if (!p1 || gr.killed || !Place(body, me) || !Place(p1, at)) return;
    const float d = std::hypot(at[0] - me[0], at[2] - me[2]);
    if (std::isfinite(d) && d <= 2500.0f) return;
    for (const uintptr_t field : { 0x30u, 0x1170u, 0x11D0u })
        mem::SafeWrite(reinterpret_cast<void*>(p1 + field), gr.safe, sizeof(gr.safe));
    LOG("ndesu grab: player 1 %.0f m from it at the grab's end: put back where he was caught (%.0f %.0f %.0f)", d / 100.0f, gr.safe[0],
        gr.safe[1], gr.safe[2]);
}

// Eaten: dead in its hand, in the eaten's last pose (user, 2026-11-22: "Chris plays his death on the ground instead of Leon's, in the
// Ndesu's hands"), a few frames before its side ends (his move ends with it: the stand's frame between them).
void KillEaten(Grab& gr) {
    if (gr.killed) return;
    gr.killed = true;
    if (PlayerInfiniteHealth(0) || PlayerInvincible(0)) {  // "Santé infinie" / "Invincible": eaten, not killed
        LOG("ndesu grab: eaten, player 1 spared (infinite health / invincible)");
        return;
    }
    const uintptr_t p1 = actors::Player(0);
    float frame = static_cast<float>(kGiga[GrabSlot(gr, 3)].frames - 1);
    uint32_t action = 0;
    if (p1 && mem::Read(p1 + 0x10E0, action) && action == 0x81) mem::Read(p1 + 0x398, frame);  // his own move's frame (carrier 0x81)
    KillPlayer1InMovePose(p1, GrabMirrored(gr, 3) ? "melee.ndesu_grab_dead_m" : "melee.ndesu_grab_dead", frame);
}

void GrabTick(uintptr_t body, ULONGLONG now) {
    Grab& gr = g_grab;
    g_grabInputWanted = gr.stage == 0 && gr.body == body;
    g_grabHolder = gr.stage >= 0 && gr.body == body ? body : 0;
    if (!g_grabHolder.load(std::memory_order_relaxed)) g_grabCameraRaise.store(0.0f, std::memory_order_relaxed);
    if (gr.stage != 0) SetNdesuGrabPrompts(-1.0f, false);
    if (gr.stage < 0 || gr.body != body) return;
    const int k = GrabSlot(gr, gr.stage);
    if (g_giga.playing == k) gr.started = true;
    if (!gr.started) {
        if (g_giga.pending != k && now - gr.since <= 1500) {  // refused at once: asked again
            const bool ok = PlayGiga(body, k, now);
            LOG("ndesu grab: %s asked again: %s", kGiga[k].name, ok ? "asked" : "refused");
        }
        if (now - gr.since > 1500) {
            LOG("ndesu grab: %s never started: given up", kGiga[k].name);
            if (gr.stage == 3) KillEaten(gr);  // eaten all the same
            if (!gr.killed) SettleGrab(gr);
            EndGrabSafely(gr, body);
            gr.stage = -1;
            g_grabHolder = 0;
        }
        return;
    }
    const uintptr_t p1 = actors::Player(0);
    // Research: his action's changes while held, his place against its hands (twice a second).
    if (p1) {
        uint32_t pa = 0xFFFFFFFF;
        int16_t health = 0;
        mem::Read(p1 + 0x10E0, pa);
        mem::Read(p1 + 0x1364, health);
        if (pa != gr.p1Action) {
            if (gr.p1Action != 0xFFFFFFFF) LOG("ndesu grab: %s: player 1's action %X -> %X (health %d)", kGiga[k].name, gr.p1Action, pa, health);
            gr.p1Action = pa;
        }
        if (now >= gr.placeLogAt) {
            gr.placeLogAt = now + 500;
            float me[3]{}, him[3]{}, hips[3]{}, facing = 0.0f;
            if (Place(body, me) && Place(p1, him) && Facing(body, facing)) {
                uintptr_t joints = 0;  // his hips: the first joint's world place (wesker_moves.cpp ReadHip)
                const bool hipsOk = mem::Read(p1 + 0x318, joints) && joints && mem::SafeRead(reinterpret_cast<void*>(joints + 0x80), hips, sizeof(hips));
                float nearest = 1e9f;
                for (const uint8_t hand : { uint8_t{ 10 }, uint8_t{ 16 } }) {
                    float h[3]{};
                    if (hipsOk && JointWorldById(body, hand, h))
                        nearest = std::min(nearest, std::sqrt((h[0] - hips[0]) * (h[0] - hips[0]) + (h[1] - hips[1]) * (h[1] - hips[1]) +
                                                              (h[2] - hips[2]) * (h[2] - hips[2])));
                }
                const float off = Wrap(std::atan2(him[0] - me[0], him[2] - me[2]) * 57.29578f - facing);
                LOG("ndesu grab: %s: player 1 %.1f m from it (%+.0f deg off its facing, %.0f cm up), his hips %.0f cm up, its nearest hand %.0f "
                    "cm from them (his action %X, health %d)", kGiga[k].name, std::hypot(him[0] - me[0], him[2] - me[2]) / 100.0f, off,
                    him[1] - me[1], hipsOk ? hips[1] - him[1] : -1.0f, nearest, pa, health);
            }
        }
    }
    // Held on its hand: the hold and the eaten all along, an escape while Leon is still in the Gigante's hand - until its own frame (user,
    // 2026-11-24: "in the stab animation he shifts and is a little to the side": both escapes were held 60 frames; research/re4r_anims/
    // escape_release.py, Leon's hips against its hand: the struggle's 0025 leaves it at 68-72, the knife's 0020 holds him to 108, both
    // stabs in its hand, and leaves it at 112).
    const float release = gr.stage == 2 ? 110.0f : 68.0f;
    if (p1) {
        uint32_t pa = 0;
        float chrisFrame = 0.0f;
        const bool moving = mem::Read(p1 + 0x10E0, pa) && pa == 0x81 && mem::Read(p1 + 0x398, chrisFrame);
        const bool held = moving && (gr.stage == 0 || gr.stage == 3 || chrisFrame < release);
        // its side's frame (both sides start together), his own while its side is not seen playing yet
        const float frame = g_giga.playing == GrabSlot(gr, gr.stage) ? g_giga.frame : chrisFrame;
        const float up = held ? HoldHipsOnHand(gr, body, p1, gr.stage, frame) : -1.0f;
        g_grabCameraRaise.store(up > 0.0f ? std::max(0.0f, up - 100.0f) : 0.0f, std::memory_order_relaxed);
        // An escape's drop (past its held frames): back inside the arena's walls.
        if (moving && (gr.stage == 1 || gr.stage == 2) && chrisFrame >= release) SettleGrab(gr);
        // The knife escape's stabs heard (user, 2026-11-23: "no knife sound when I get free with the knife"; 2026-11-24: "still no stab
        // sound when I stab it to make it let go" - his knife hand within 45 cm of its wrist joint never came: Chris is held in its palm, 50-70
        // cm past it): at Leon's two stabs into the Gigante's hand in RE4 Remake's pair (research/re4r_anims/knife_escape_stabs.py: his
        // right hand at 6.7 then 11.4 m/s, into its fingers at 25 / 19 cm, frames 50 / 108 of jack_pl 0020 = Chris's move) - the knife's
        // slash (its bank's 1) and the Ndesu's flesh hit (its bank's 251), at his hand. His move's frames only once it plays (the hold's
        // frame stays a moment after the stage begins).
        static constexpr float kKnifeStabFrames[2] = { 50.0f, 108.0f };
        float mine[3]{};
        if (gr.stage == 2 && moving && gr.stabs < 2 && now - gr.since > 250 && chrisFrame >= kKnifeStabFrames[gr.stabs] &&
            chrisFrame < kKnifeStabFrames[gr.stabs] + 30.0f && JointWorldById(p1, 9, mine)) {
            if (!PlayRe4rStab()) {  // without its files: the knife's swing and the Ndesu's 251, as before
                uintptr_t knife = 0;
                using PlaySeFn = void(__fastcall*)(void* unit, void* edx, int id, const float* position);
                __try {
                    if (mem::Read(p1 + 0x2634, knife) && knife)
                        reinterpret_cast<PlaySeFn>(mem::Rva(0x7570E0))(reinterpret_cast<void*>(knife), nullptr, 1, mine);
                    reinterpret_cast<PlaySeFn>(mem::Rva(0x7570E0))(reinterpret_cast<void*>(body), nullptr, 251, mine);
                } __except (EXCEPTION_EXECUTE_HANDLER) {
                }
            }
            ++gr.stabs;
            LOG("ndesu grab: the knife escape's stab %d at his frame %.0f", gr.stabs, chrisFrame);
        }
    }
    // Eaten: dead in its hand a few frames before its side's end.
    if (gr.stage == 3 && g_giga.playing == k && !gr.killed) {
        float frame = 0.0f;
        mem::Read(body + 0x380 + 0x18, frame);
        if (frame >= kGiga[k].frames - 8) KillEaten(gr);
    }
    if (g_giga.playing != k) {  // its side over
        LOG("ndesu grab: %s over after %.1f s", kGiga[k].name, (now - gr.since) / 1000.0f);
        if (gr.stage == 0) {  // held to its end: eaten
            SetNdesuGrabPrompts(-1.0f, false);
            StartGrabStage(body, 3, now);
        } else {
            if (gr.stage == 3) KillEaten(gr);
            if (!gr.killed || PlayerInfiniteHealth(0) || PlayerInvincible(0)) SettleGrab(gr);  // alive (spared when eaten too)
            EndGrabSafely(gr, body);
            gr.stage = -1;
            g_grabHolder = 0;
        }
        return;
    }
    // The struggle and the knife while held.
    if (gr.stage == 0 && p1) {
        const float dt = std::min(0.1f, (now - gr.lastTick) / 1000.0f);
        gr.lastTick = now;
        const bool open = now - gr.since >= kGrabPromptAfter;
        const int presses = g_grabPressCount.exchange(0);
        const bool knife = g_grabKnifeUsable.load(std::memory_order_relaxed);
        const bool knifePress = g_grabKnifePress.exchange(0) > 0;
        if (open) {
            gr.gauge = std::max(0.0f, gr.gauge - 0.12f * dt) + presses / kGrabPresses;
            SetNdesuGrabPrompts(gr.gauge, knife);
            if (knife && knifePress) {
                LOG("ndesu grab: the knife's escape (the struggle at %.0f %%)", gr.gauge * 100.0f);
                g_ndesuKnifeWearDue = true;  // its durability cost (render thread, GrabInputTick)
                SetNdesuGrabPrompts(-1.0f, false);
                StartGrabStage(body, 2, now);
                return;
            }
            if (gr.gauge >= 1.0f) {
                LOG("ndesu grab: the struggle won");
                SetNdesuGrabPrompts(-1.0f, false);
                StartGrabStage(body, 1, now);
                return;
            }
        }
    }
    // The hold's damage, by steps of a quarter second of the game's time, never under kGrabFloor; held and eaten never at the dying state's
    // 1 (its countdown would kill him on the ground before the eaten's end).
    if ((gr.stage == 0 || (gr.stage == 3 && !gr.killed)) && p1) {
        int16_t health = 0, maximum = 1000;
        if (mem::Read(p1 + 0x1364, health) && health > 0 && health < kGrabFloor) mem::Write<int16_t>(p1 + 0x1364, kGrabFloor);
        // None with "Santé infinie" or "Invincible" (user, 2026-11-22: "why does Chris lose health in the Gigante's grab with infinite
        // health checked?" - written here, past SubHealth where those options stand).
        const bool spared = PlayerInfiniteHealth(0) || PlayerInvincible(0);
        if (gr.stage == 0 && now >= gr.drainAt && !spared) {
            gr.drainAt = now + 250;
            if (!mem::Read(p1 + 0x1366, maximum) || maximum <= 0) maximum = 1000;
            const int step = kGrabDrainPerSecond / 4;  // (a quarter second's)
            if (mem::Read(p1 + 0x1364, health) && health > kGrabFloor)
                mem::Write<int16_t>(p1 + 0x1364, static_cast<int16_t>(std::max<int>(kGrabFloor, health - step)));
        }
    }
}

void WidenHands(uintptr_t body, bool wide);  // below
void KickOnRightLeg(uintptr_t body, bool right);  // below

// The move playing: over when its slam ends (or stuck 4 s past its length).
void GigaTick(uintptr_t body, uint32_t action, ULONGLONG now) {
    Giga& s = g_giga;
    if (s.pending >= 0 && now - s.askedAt > 1500) {
        LOG("ndesu gigante: %s never started (its action %X)", kGiga[s.pending].name, action);
        s.pending = -1;
    }
    if (s.playing < 0) return;
    const GigaMove& m = kGiga[s.playing];
    uint16_t layerMotion = 0;
    float frame = 0.0f;
    mem::Read(body + 0x380 + 4, layerMotion);
    mem::Read(body + 0x380 + 0x18, frame);
    const uint32_t carrier = CarrierOf(s.playing);
    if (!s.sawOurs && action == carrier) {
        s.sawOurs = true;
        LOG("ndesu gigante: %s: its layer 0 plays motion %X at frame %.0f (ours %X)", m.name, layerMotion, frame, s.motion);
    }
    // (a loop: its own limit, ChainTick ends it)
    const ULONGLONG longest = m.loop ? m.loopMs + 4000ull : static_cast<ULONGLONG>(m.frames) * 1000 / 60 + 4000;
    if (action != carrier || now - s.startedAt > longest) {
        LOG("ndesu gigante: %s over (its action %X, last frame %.0f, %llu ms)", m.name, action, s.lastFrame, now - s.startedAt);
        if (action == carrier) Request(body, kWait);  // its slam stuck past our motion
        WidenHands(body, false);
        KickOnRightLeg(body, false);
        if (g_re4Fast) {  // its next motion's own speed (the game's SetMotion sets it too)
            mem::Write<float>(body + 0x380 + 0x24, 1.0f);
            g_re4Fast = false;
        }
        s.playing = -1;
        return;
    }
    s.lastFrame = frame;
    s.frame = frame;
    // The big jump's flight twice as fast (user, 2026-11-23: "RE4 Remake's jump is still buggy: it flies in the air for a long while" -
    // its run-up 2.4 s, then 1.8 s in the air): its layer 0's speed 2 while in the air, 1 again for its landing's slam.
    // RE4 (2005)'s attacks at their slider's speed.
    if (Re4Attack(s.playing)) {
        mem::Write<float>(body + 0x380 + 0x24, g_re4AttackSpeed.load(std::memory_order_relaxed));
        g_re4Fast = true;
    } else if (g_re4Fast) {
        mem::Write<float>(body + 0x380 + 0x24, 1.0f);
        g_re4Fast = false;
    }
    {
        static bool flying = false;
        const bool air = m.slot == 23;
        if (air) mem::Write<float>(body + 0x380 + 0x24, 2.0f);
        else if (flying) mem::Write<float>(body + 0x380 + 0x24, 1.0f);
        flying = air;
    }
    // Its catches (no blow: StartGrabStage on its hands' nearness to player 1's chest in the move's catch frames). The perfect dodge and
    // the parries (user, 2026-11-22: "its grab seems to ignore the perfect dodge and the parries") see an enemy's ARMED attack shapes
    // (+0xBE): its hands' (22 the right one, 25 the left) armed from a few frames before the catch to its end, every frame (the game turns
    // them off between frames; armed so, they deal no damage - tried 2026-11-22); no catch on a player hidden from the blows (a dodge's
    // window, a perfect dodge, the game's own dodges with their hurt shapes off, "Invincible") or who just parried.
    const bool catching = m.catchFrom >= 0 && g_grab.stage < 0 && frame >= m.catchFrom - 12 && frame <= m.catchTo;
    if ((catching || s.handsArmed) && g_setShape) {
        for (const uint32_t shape : { 22u, 25u }) {
            __try {
                g_setShape(reinterpret_cast<void*>(body + 0x1290), nullptr, shape, catching ? 1u : 0u, catching ? 0x000F0004u : 0xFFFFFFFFu,
                           catching ? 0x2Fu : 0u);
            } __except (EXCEPTION_EXECUTE_HANDLER) {
            }
        }
        if (catching != s.handsArmed) LOG("ndesu gigante: %s frame %.0f: its hands %s for its catch", m.name, frame, catching ? "armed" : "disarmed");
        s.handsArmed = catching;
    }
    if (m.catchFrom >= 0 && g_grab.stage < 0 && frame >= m.catchFrom && frame <= m.catchTo) {
        const uintptr_t p = actors::Player(0);
        float at[3]{};
        bool hidden = PlayerInvincible(0) || Player1DodgeHidden() || ParriedWithin(800);
        if (p && !hidden) {  // the game's own dodges: his hurt shapes (type 1) all off
            uintptr_t array = 0;
            uint32_t count = 0;
            bool any = false, on = false;
            if (mem::Read(p + 0x1290 + 4, array) && array && mem::Read(p + 0x1290 + 0x18, count) && count <= 64)
                for (uint32_t i = 0; i < count; ++i) {
                    uintptr_t shape = 0;
                    uint32_t type = 0;
                    uint8_t live = 0;
                    if (!mem::Read(array + 4 * i, shape) || !shape || !mem::Read(shape + 0xC4, type) || type != 1) continue;
                    any = true;
                    if (mem::Read(shape + 0xBD, live) && live) on = true;
                }
            hidden = any && !on;
        }
        if (hidden && !s.catchRefusedLogged) {
            LOG("ndesu grab: %s: its catch refused at frame %.0f (player 1 hidden from the blows or parried)", m.name, frame);
            s.catchRefusedLogged = true;
        }
        if (p && !hidden && mem::SafeRead(reinterpret_cast<void*>(p + 0x30), at, sizeof(at))) {
            for (const uint8_t hand : { uint8_t{ 10 }, uint8_t{ 16 } }) {
                float h[3]{};
                if (!JointWorldById(body, hand, h)) continue;
                const float d = std::sqrt((h[0] - at[0]) * (h[0] - at[0]) + (h[1] - at[1] - 100.0f) * (h[1] - at[1] - 100.0f) +
                                          (h[2] - at[2]) * (h[2] - at[2]));
                if (d < kGrabReach) {
                    LOG("ndesu grab: %s: its hand %d caught player 1 (%.0f cm from his chest) at frame %.0f", m.name, hand, d, frame);
                    StartGrabStage(body, 0, now, hand);
                    return;
                }
            }
        }
    }
    // Its chains (the jump, the charge, the sweeps, the slam's backhand): the next part a few frames before the end (or at cutAt); a loop's
    // end near the player or after its time.
    if (m.next >= 0 && s.pending < 0) {
        bool go = false;
        if (m.loop) {
            const uintptr_t p = actors::Player(0);
            float me[3]{}, him[3]{};
            const float d = p && Place(body, me) && Place(p, him) ? std::hypot(him[0] - me[0], him[2] - me[2]) : 1e9f;
            go = (d <= m.loopNear && now - s.startedAt > 1000) || now - s.startedAt > m.loopMs;
        } else {
            go = frame >= (m.cutAt >= 0 ? m.cutAt : m.frames - 3);
        }
        if (go) {
            const int next = m.next;
            LOG("ndesu gigante: %s -> %s at frame %.0f", m.name, kGiga[next].name, frame);
            PlayGiga(body, next, now);
            return;
        }
    }
    // The blows' research (see Giga): player 1 against its hands in each blow window, one line at the window's end.
    int in = -1;
    for (int k = 0; k < 2; ++k)
        if (m.blows[k][0] >= 0 && frame >= m.blows[k][0] && frame <= m.blows[k][1]) in = k;
    // Its head's attack shape (26) on with its arms in a head move's blows (the slam's events arm 20-25 only; armed again every frame:
    // the game turns its shapes off between frames), off after.
    if (m.head && g_setShape) {
        const bool headOn = in >= 0;
        if (headOn || s.headArmed) {
            __try {
                g_setShape(reinterpret_cast<void*>(body + 0x1290), nullptr, 26, headOn ? 1u : 0u, headOn ? 0x000F0004u : 0xFFFFFFFFu,
                           headOn ? 0x2Fu : 0u);
            } __except (EXCEPTION_EXECUTE_HANDLER) {
            }
            if (headOn != s.headArmed) LOG("ndesu gigante: %s frame %.0f: its head %s", m.name, frame, headOn ? "armed" : "disarmed");
            s.headArmed = headOn;
        }
    }
    const uintptr_t p1 = actors::Player(0);
    float p1At[3]{};
    if (in >= 0 && p1 && mem::SafeRead(reinterpret_cast<void*>(p1 + 0x30), p1At, sizeof(p1At))) {
        if (s.blow != in) {
            s.blow = in;
            s.nearest = 1e9f;
        }
        // Its hands, or its feet in a kick (its foot targets 21 / 25).
        const bool kick = CarrierOf(s.playing) == kKick;
        for (const uint8_t hand : { uint8_t{ kick ? 21u : 10u }, uint8_t{ kick ? 25u : 16u } }) {
            float h[3]{};
            if (!JointWorldById(body, hand, h)) continue;
            const float d = std::sqrt((h[0] - p1At[0]) * (h[0] - p1At[0]) + (h[1] - p1At[1] - 90.0f) * (h[1] - p1At[1] - 90.0f) +
                                      (h[2] - p1At[2]) * (h[2] - p1At[2]));
            if (d < s.nearest) {
                const float yaw = s.facing / 57.29578f, dx = h[0] - s.from[0], dz = h[2] - s.from[2];
                s.nearest = d;
                s.nearestFrame = frame;
                s.nearestHand = hand;
                s.handForward = dx * std::sin(yaw) + dz * std::cos(yaw);
                s.handAside = dx * std::cos(yaw) - dz * std::sin(yaw);
                s.handUp = h[1] - p1At[1];
            }
        }
    } else if (in < 0 && s.blow >= 0) {
        LOG("ndesu gigante: %s blow %d: player 1 %.1f m away at its start; its hand %d came within %.0f cm of his chest at frame %.0f, "
            "%.1f m ahead of its start, %+.1f m aside, %.1f m above his feet", m.name, s.blow + 1, s.startDistance / 100.0f, s.nearestHand,
            s.nearest, s.nearestFrame, s.handForward / 100.0f, s.handAside / 100.0f, s.handUp / 100.0f);
        s.blow = -1;
    }
}

// Its kick's hit shapes widened on foot (user, 2026-11-21: "too near no contact, a little too far no contact either: it needs a very
// precise distance"): its attack shapes (list at unit +0x1290: +4 array, +0x18 count; a shape: +0xC4 type, 0 = attack, +0xB8 its two
// joints, +0xA8 its radius, cm - research/ndesu/shape_fields.py) on its left shin (joints 23-24, radius 25) and foot (24-25, radius 65)
// get 70 / 90 while the players fight on foot, their own radius back after.
struct WideShape {
    uint32_t joints;
    float native, wide;
};
constexpr WideShape kWideKick[] = { { 0x00180017, 25.0f, 70.0f }, { 0x00190018, 65.0f, 90.0f } };
// Its hands and forearms widened while it plays the Gigante's moves (user, 2026-11-22: "some blows hit, most do not"; its left hand's shape
// is 26 cm, the right one 65): the right hand (joints 10-31) and left hand (16-41) 110, the forearms (8-10, 14-16, 25) 60.
constexpr WideShape kWideHands[] = { { 0x001F000A, 65.0f, 110.0f }, { 0x00290010, 26.0f, 110.0f }, { 0x000A0008, 25.0f, 60.0f },
                                     { 0x0010000E, 25.0f, 60.0f }, { 0x00040004, 150.0f, 90.0f } };  // its head (the dive) 150 -> 90

void WidenShapes(uintptr_t body, bool wide, const WideShape* table, size_t count, const char* what);

void WidenKick(uintptr_t body, bool wide) { WidenShapes(body, wide, kWideKick, sizeof(kWideKick) / sizeof(kWideKick[0]), "kick"); }
void WidenHands(uintptr_t body, bool wide) { WidenShapes(body, wide, kWideHands, sizeof(kWideHands) / sizeof(kWideHands[0]), "hands"); }

// Its kick's two attack shapes (15: its left shin, joints 23-24; 17: its left foot, 24-25) put on its right leg (19-20, 20-21) while a right
// foot's kick plays, and back (only those two: its own right leg's shapes 16 / 18 have these joints already).
int g_kickMoved[2] = { -1, -1 };
uintptr_t g_kickMovedBody = 0;
void KickOnRightLeg(uintptr_t body, bool right) {
    static constexpr uint32_t kLeft[2] = { 0x00180017, 0x00190018 }, kRight[2] = { 0x00140013, 0x00150014 };
    uintptr_t list = body + 0x1290, array = 0;
    uint32_t count = 0;
    if (!body || !mem::Read(list + 4, array) || !array || !mem::Read(list + 0x18, count) || count > 64) return;
    if (!right) {
        if (g_kickMovedBody == body)
            for (int k = 0; k < 2; ++k) {
                uintptr_t shape = 0;
                uint32_t joints = 0;
                if (g_kickMoved[k] >= 0 && static_cast<uint32_t>(g_kickMoved[k]) < count && mem::Read(array + 4 * g_kickMoved[k], shape) && shape &&
                    mem::Read(shape + 0xB8, joints) && joints == kRight[k]) {
                    mem::Write<uint32_t>(shape + 0xB8, kLeft[k]);
                    LOG("ndesu gigante: its kick's shape %d back on its left leg", g_kickMoved[k]);
                }
            }
        g_kickMoved[0] = g_kickMoved[1] = -1;
        g_kickMovedBody = 0;
        return;
    }
    for (uint32_t i = 0; i < count; ++i) {
        uintptr_t shape = 0;
        uint32_t type = 1, joints = 0;
        if (!mem::Read(array + 4 * i, shape) || !shape || !mem::Read(shape + 0xC4, type) || type != 0 || !mem::Read(shape + 0xB8, joints))
            continue;
        for (int k = 0; k < 2; ++k)
            if (joints == kLeft[k]) {
                mem::Write<uint32_t>(shape + 0xB8, kRight[k]);
                g_kickMoved[k] = static_cast<int>(i);
                g_kickMovedBody = body;
                LOG("ndesu gigante: its kick's shape %u (joints %08X) on its right leg (%08X)", i, joints, kRight[k]);
            }
    }
}

void WidenShapes(uintptr_t body, bool wide, const WideShape* table, size_t entries, const char* what) {
    uintptr_t list = body + 0x1290, array = 0;
    uint32_t count = 0;
    if (!body || !mem::Read(list + 4, array) || !array || !mem::Read(list + 0x18, count) || count > 64) return;
    for (uint32_t i = 0; i < count; ++i) {
        uintptr_t shape = 0;
        uint32_t type = 1, joints = 0;
        float radius = 0.0f;
        if (!mem::Read(array + 4 * i, shape) || !shape || !mem::Read(shape + 0xC4, type) || type != 0 || !mem::Read(shape + 0xB8, joints) ||
            !mem::Read(shape + 0xA8, radius))
            continue;
        for (size_t k = 0; k < entries; ++k) {
            const WideShape& w = table[k];
            if (joints != w.joints) continue;
            const float from = wide ? w.native : w.wide, to = wide ? w.wide : w.native;
            if (std::fabs(radius - from) < 0.5f) {
                mem::Write<float>(shape + 0xA8, to);
                LOG("ndesu driver: its %s' shape %u (joints %08X) radius %.0f -> %.0f", what, i, joints, radius, to);
            }
        }
    }
}

// The game's camera runs a cutscene: viewport 0's controller ([[RVA 0xE3457C] +0x34] +0x1B0, camera.cpp CameraOwner) is a
// uCameraCallback (research/ndesu/camera_rec.py, 2026-11-22: the plaga's cutscene; uCameraQFPS in play).
bool CutsceneCamera() {
    uintptr_t a = 0, ctrl = 0, cam = 0;
    if (!mem::Read(reinterpret_cast<uintptr_t>(mem::Rva(0xE3457C)), a) || !a || !mem::Read(a + 0x34, ctrl) || !ctrl ||
        !mem::Read(ctrl + 0x1B0, cam) || !cam)
        return false;
    const char* name = UnitClassName(cam);
    return name && std::strcmp(name, "uCameraCallback") == 0;
}

// Its plaga out on the ground (user, 2026-11-22: "on the truck it stays 10-20 s on the ground so I can hurt it; on foot it gets up 1-2 s
// after the cutscene"). cEm45ActPlagaWait (1A after its health ran out, 1B after its legs' damage 19; init VA 0x8E60E0, update VA 0x8E62E0,
// research/ndesu/plaga_state.py) goes by its object's phase +0x14: 0 its parasite parts [body +0x1F64..0x1F74] come out, 1 held while its
// target ([body +0x1040]) rides a turret in its state 4 (VA 0x837FD0: [P+0x1B0] == P+0x2DE0 and [[P+0x250]+0x10]+4 == 4 - the truck's
// long time on the ground), 2 its timer +0x20 counts down (1B 240 = 8 s at 30 a second, [0x1119884]; 1A 0, [0x11EE87C]), 3 its getup
// (motion 0x1A / 0x56) then done. On foot phase 1 passes at once and the timer ran out during the cutscene: the timer is held at
// kPlagaDownSeconds (its speed boost made up for) while the cutscene's camera runs, then counts down from there.
constexpr float kPlagaDownSeconds = 10.0f;  // user, 2026-11-22: "10 s are enough"

ULONGLONG g_plagaHeldAt = 0, g_plagaCutsceneEnd = 0;  // when its time on the ground was set / the cutscene ended (the log's durations)

// ---- The climb on its plaga while it kneels (user, 2026-11-22: "while it kneels, a prompt to climb on it as in RE4 to attack with the
// knife; after a short timer the character gets down; if the knife breaks the timer stops at once"; "the knife's blows must hurt the
// parasite itself: the only way to really beat the Gigante"). RE4 Remake's pair parasite_attack (both sides, tools/make_gigante.py): its
// side kGiga 45-48 the starts from its front / back / left / right, 49 the idle loop on its back, 50-52 the attacks, 53 the end; Chris's
// ClimbMotion 0-8 the same (StartNdesuClimbMove). Its side played on its layer 0 while it stays in its PlagaWait (its timer held meanwhile),
// Chris placed each frame from its root by RE4 Remake's pair (kClimbTables, without collision; swept back inside at the end).
constexpr int kClimbGigaFirst = 45;
constexpr float kClimbReach = 450.0f;      // cm from it: the prompt
// On its back (user, 2026-11-22: "closer to RE4 original: a button to mash and a timer on its back, at the timer's end Chris gets down; the
// faster you mash, the more blows, the animation sped up - about fifteen blows for fast players, six at least for slow ones; fifteen blows
// take half its health"; "the QTE's button chosen at random between action, partner action and run; the wrong button first: it catches
// Chris and throws him, ending it as in RE4 - until RE4's own catch is converted, Chris gets down and loses health, unless his health is
// infinite or he is invincible"): kClimbTopMs on its back, its blows chained while the button is mashed, their speed from the mashing rate.
constexpr ULONGLONG kClimbTopMs = 8000;
constexpr float kClimbSlowest = 0.63f, kClimbFastest = 1.6f;  // the blows' speed: 6 blows in its time at the slowest, 15 at the fastest
constexpr ULONGLONG kClimbMashKeep = 600;  // a press within this keeps the blows going
constexpr int kClimbWrongDamage = 400;     // the wrong button: its health lost (to 2 at least)
// The wrong button counted only once the prompt has shown that long (user, 2026-11-22: thrown off 21 ms after reaching its back, before the
// prompt could show - a press made in advance).
constexpr ULONGLONG kClimbWrongGraceMs = 400;
// His height on it is his motions' (user, 2026-11-22: "still too high"; measured: his origin kept on the ground by the game, 0.0 all along,
// whatever was written there - his hips 330-340 cm up on its back from Chris's body scale on Leon's 3 m): tools/make_gigante.py converts his
// climb with --lift 100 (the world's scale).
// On its back from this frame of the climb up (user, 2026-11-22: "the prompt comes very late: Chris waits almost 5 s on top"): RE4 Remake's
// starts reach its back at frames 105-120 and settle by 140 (kClimbTables: Leon's hips at their height, still) - the rest of their 363
// frames is waiting in place.
constexpr float kClimbOnTop = 140.0f;
// On its back, nearer its plaga (user, 2026-11-22: "when he stabs he is a little far: bring him fifteen centimetres closer to the parasite"):
// along his own facing (he faces it there).
constexpr float kClimbCloser = 15.0f;
// Its own getup from this frame of Chris's descent (user, 2026-11-22: "you played the Ndesu's getup a second too early: Chris went through
// it, it was too high too fast"): RE4 Remake's 0510 keeps Leon on its back up to ~95 (lifted by the Gigante getting up), he jumps off
// then and lands at ~140 (kClimbTables[8]).
constexpr float kClimbRiseFrame = 75.0f;
std::atomic<ULONGLONG> g_climbOnBackAt{ 0 };  // when he reached its back (real time, the render thread's grace)
constexpr uint32_t kClimbKeys[3] = { 0x0F, 0x10, 0x04 };  // the game's action, partner action and run buttons
// Each attack's knife blow: Leon's right hand at its fastest (frames 19 / 20 / 22, measured on RE4 Remake's motions, 2026-11-22: one blow
// each, nothing after frame ~50 of their 326).
constexpr float kClimbStabFrame[3] = { 19.0f, 20.0f, 22.0f };
// Their order and length (user, 2026-11-22: "the blows are choppy, only backhands - he goes back and forth with backhand and forehand";
// measured on Leon's knife hand, 2026-11-22: 0506 goes from the centre to his left and up, 0507 from there back to the centre, 0508 from the
// centre to his left again): A, B, C, B, A, B..., each to its own end (A / B 45 frames, C 60: its hand up by then).
int ClimbBlowPart(int n) { return n % 2 == 0 ? 6 : ((n - 1) / 2) % 2 == 0 ? 5 : 7; }
float ClimbChainFrame(int part) { return part == 7 ? 60.0f : 45.0f; }
// Its damage (user, 2026-11-22: "each climb not cut by the knife breaking takes a little more than a third of its main parasite's health, so
// it is beaten in three climbs"; then "fifteen blows take half its health": the fast need two climbs, the slow three or more): each blow
// the option's share (50 % by default) of its main plaga's full health / kClimbBlows, kClimbBlows at most a climb.
constexpr int kClimbBlows = 15;
std::atomic<float> g_climbShare{ 0.50f };
std::atomic<int> g_climbKey{ -1 };          // the QTE's button this climb (kClimbKeys index), -1 none (game -> render)
std::atomic<int> g_climbMashes{ 0 };        // its presses (render -> game)
std::atomic<float> g_climbRate{ 0.0f };     // its presses a second, the last second (render)
std::atomic<ULONGLONG> g_climbLastMash{ 0 };  // the last press (DriverNow)
std::atomic<bool> g_climbWrong{ false };    // the wrong button pressed first (render -> game)
// "Combat du Ndesu : escalade, toujours la touche action" (user, 2026-11-22: "always the action key, so it cannot be missed: just mash fast;
// it blocks the random choice"): no random button, no wrong one.
std::atomic<bool> g_climbActionOnly{ false };
std::atomic<float> g_climbWear{ 5.0f };  // the knife's durability units a blow (its option's slider)
constexpr float kClimbYaw[4] = { 180.0f, 0.0f, -90.0f, 90.0f };  // his facing against its own at each start (F, B, L, R)
struct Climb {
    int stage = -1;   // -1 none, 0 climbing up, 1 on its back, 2 a blow, 3 getting down
    int part = -1;    // its kClimbGigaFirst + part / Chris's part playing (0-8)
    uintptr_t body = 0;
    ULONGLONG since = 0, topUntil = 0;
    float safe[3]{};  // where he climbed from (his collision swept from there at the end)
    uint32_t native = 0, nativeMode = 0;  // its layer 0's own motion and mode when he climbed (given back after)
    bool stabbed = false;
    bool risePending = false;  // its own getup still to start (kClimbRiseFrame of his descent)
    int attacks = 0;
    int budget = 0, dealt = 0;  // its plaga's health this climb's kClimbBlows blows take / taken so far
};
Climb g_climb;  // game thread
// Its main plaga (the one with the most health at the fight's start: 26000 against the small ones' 8000, MODLOG) and its full health.
uintptr_t g_mainPlagaOf = 0, g_mainPlaga = 0;
int g_mainPlagaFull = 0;
std::atomic<uint32_t> g_climbMotion{ 0 };   // its layer 0 motion while climbing (NdesuGiganteMotion refuses its own meanwhile)
std::atomic<uintptr_t> g_climbBody{ 0 };
std::atomic<bool> g_climbOffer{ false };    // the prompt "monter sur le Ndesu" (game thread -> render)
std::atomic<bool> g_climbOnBack{ false };   // on its back: the prompt "attaque"
std::atomic<bool> g_climbKnife{ false };    // a usable knife (render thread)
std::atomic<int> g_climbAsk{ 0 }, g_climbStab{ 0 };  // presses (render -> game)
std::atomic<bool> g_climbOn{ true };        // "Combat du Ndesu : monter sur le Ndesu à genou"
std::atomic<bool> g_climbWearDue{ false };

bool ClimbSetMotion(uintptr_t body, uint32_t motion, uint32_t mode, float blend) {
    using SetMotionFn = uint32_t(__fastcall*)(void* self, void* edx, uint32_t layer, uint32_t motion, float blend, float start, float speed,
                                              uint32_t mode);
    __try {
        reinterpret_cast<SetMotionFn>(mem::Rva(0x44CFF0))(reinterpret_cast<void*>(body), nullptr, 0, motion, blend, 0.0f, 1.0f, mode);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

void ClimbPlagaTimer(uintptr_t body, uint32_t action, float seconds, bool atLeast);  // below

// Both sides of one part (its motion on its layer 0, Chris's move at the next render frame). Chris's descent: its own getup instead of RE4
// Remake's (user, 2026-11-22: "while Chris gets down the Ndesu plays the Gigante's getup, then it is put back on the ground and plays its
// native getup: cut RE4's and start the native one when Chris gets down") - its requests free again, its plaga's time ended now.
bool ClimbPlay(Climb& c, int part, ULONGLONG now) {
    if (part == 8) {
        g_climbMotion = 0;  // its own requests free again: its kneel goes on until its getup (ClimbTick, kClimbRiseFrame)
        c.risePending = true;
        const bool his = StartNdesuClimbMove(part, c.body);
        c.part = part;
        c.since = now;
        c.stabbed = false;
        LOG("ndesu climb: Chris gets down (%s), the Ndesu's own getup", his ? "queued" : "refused");
        return his;
    }
    const uint32_t motion = GiganteMotion(c.body, kGiga[kClimbGigaFirst + part].slot);
    if (!motion) return false;
    g_climbMotion = motion;
    const bool its = ClimbSetMotion(c.body, motion, c.nativeMode, part == 0 || part <= 3 ? 15.0f : 6.0f);
    const bool his = StartNdesuClimbMove(part, c.body);
    c.part = part;
    c.since = now;
    c.stabbed = false;
    LOG("ndesu climb: %s: its side %s, Chris's %s", kGiga[kClimbGigaFirst + part].name, its ? "played" : "refused", his ? "queued" : "refused");
    return its && his;
}

// Its main plaga: its fifth parasite +0x1F74 (its think VA 0x8E0700 counts the four small ones +0x1F64..+0x1F70, the fifth apart; health
// int +0x1F50, 26000 full against the small ones' 8000). Found by the most health before (2026-11-22): a trainer reload mid-fight with the
// main one under 8000 took a dead small one (user: "four climbs, at least eight blows each, still alive" - two of them on a dead one).
// Its full health at least 26000: a reload mid-fight saw it damaged (half of the health left per climb was dealt, not of its full).
constexpr int kMainPlagaFull = 26000;
uintptr_t MainPlaga(uintptr_t body) {
    uintptr_t main = 0, vtable = 0;
    if (!mem::Read(body + 0x1F74, main) || !main || !mem::Read(main, vtable) || vtable != reinterpret_cast<uintptr_t>(mem::Rva(0xB83B90)))
        main = 0;
    if (g_mainPlagaOf != body || g_mainPlaga != main) {
        int health = 0;
        if (main) mem::Read(main + 0x1F50, health);
        g_mainPlagaOf = body;
        g_mainPlaga = main;
        g_mainPlagaFull = std::max(kMainPlagaFull, health);
        LOG("ndesu climb: its main plaga %08X (its fifth parasite), %d health of %d", static_cast<unsigned>(main), health, g_mainPlagaFull);
    }
    int health = 0;
    if (g_mainPlaga && mem::Read(g_mainPlaga + 0x1F50, health) && health > g_mainPlagaFull) g_mainPlagaFull = health;  // healed: its new full
    return g_mainPlaga;
}

// A knife blow on the plaga: its own virtual Damage (vtable slot 129: thiscall(shape, amount), ret 8 - as a shot on it). `amount` 0: a
// blow's share of the climb's budget; `wear`: the knife's wear (none for the end's rest).
void StabPlaga(Climb& c, int amount = 0, bool wear = true) {
    const uintptr_t plaga = MainPlaga(c.body);
    uintptr_t vtable = 0, fn = 0;
    int before = 0, after = 0;
    if (!plaga || !mem::Read(plaga, vtable) || !mem::Read(vtable + 129 * 4, fn) || !fn) {
        LOG("ndesu climb: no plaga to stab");
        return;
    }
    mem::Read(plaga + 0x1F50, before);
    if (amount <= 0) amount = c.attacks >= kClimbBlows ? c.budget - c.dealt : std::min(c.budget / kClimbBlows, c.budget - c.dealt);
    if (amount <= 0) {  // its share all taken already
        if (wear) g_climbWearDue = true;
        return;
    }
    c.dealt += amount;
    __try {
        reinterpret_cast<int(__fastcall*)(void*, void*, int, int)>(fn)(reinterpret_cast<void*>(plaga), nullptr, 0, amount);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        LOG("ndesu climb: the plaga's damage faulted");
    }
    mem::Read(plaga + 0x1F50, after);
    if (wear) g_climbWearDue = true;  // the knife's wear (render thread)
    // Its slash (the knife's swing: request 1 of the knife's own bank, se_wp01 - MODLOG) and the parasite's flesh hit and blood as a shot's.
    // At his knife hand's blade (joint 9 + 20 cm along his facing), sprayed towards his head: his origin stays on the ground while he is
    // 3.3 m up on its back, and the plaga's own +0x30 is no world place (0). The plaga's own hit as the game spawns it for a shot on one
    // (logged 2026-11-22: unit = the plaga, flags 07011600, last argument 5): its yellowish effect (user: "not blood, the parasite has an
    // effect close to blood but yellowish"), from its own hit effect +0x1530 (its common effects +0x152C are 0).
    const uintptr_t p1 = actors::Player(0);
    float hand[3]{}, head[3]{}, point[3]{}, from[3]{};
    uintptr_t knifeUnit = 0;
    if (p1 && JointWorldById(p1, 9, hand)) {
        float his = 0.0f;
        Facing(p1, his);
        point[0] = hand[0] + std::sin(his / 57.29578f) * 20.0f;
        point[1] = hand[1] - 5.0f;
        point[2] = hand[2] + std::cos(his / 57.29578f) * 20.0f;
        if (JointWorldById(p1, 4, head)) {
            from[0] = head[0], from[1] = head[1], from[2] = head[2];
        } else {
            from[0] = hand[0], from[1] = hand[1] + 60.0f, from[2] = hand[2];
        }
        // Against the plaga on the knife's side (user, 2026-11-23: "the parasite is huge: at its origin the effects are inside it - stick them to
        // the parasite but on Chris's knife side"): from his hand 25 cm towards its first joint (its own world place; +0x30 is none).
        uintptr_t joints = 0;
        uint32_t count = 0;
        float body[3]{};
        if (mem::Read(plaga + 0x318, joints) && joints && mem::Read(plaga + 0x314, count) && count > 0 && count < 256 &&
            mem::SafeRead(reinterpret_cast<void*>(joints + 0x80), body, sizeof(body)) &&
            std::hypot(body[0] - hand[0], body[2] - hand[2]) < 400.0f && std::fabs(body[1] - hand[1]) < 400.0f) {
            const float dx = body[0] - hand[0], dy = body[1] - hand[1], dz = body[2] - hand[2], len = std::sqrt(dx * dx + dy * dy + dz * dz);
            const float k = len > 25.0f ? 25.0f / len : 1.0f;
            point[0] = hand[0] + dx * k, point[1] = hand[1] + dy * k, point[2] = hand[2] + dz * k;
        }
        __try {
            using PlaySeFn = void(__fastcall*)(void* unit, void* edx, int id, const float* position);
            if (mem::Read(p1 + 0x2634, knifeUnit) && knifeUnit)
                reinterpret_cast<PlaySeFn>(mem::Rva(0x7570E0))(reinterpret_cast<void*>(knifeUnit), nullptr, 1, point);
            // The knife's flesh hit, its own bank's 251 (the trainer's knife hits on Majini: se_em10 251, PlayKnifeHit).
            reinterpret_cast<PlaySeFn>(mem::Rva(0x7570E0))(reinterpret_cast<void*>(plaga), nullptr, 251, point);
        } __except (EXCEPTION_EXECUTE_HANDLER) {
        }
        SpawnUnitHit(plaga, point, from, 4, 0x07011600, 5);
        // Its own hurt reaction, as a shot gives it (user, 2026-11-23: "what you mostly hear is the damage to the parasite"): its Damage
        // action 3 (cEm4502ActDamage, the truck's recordings), while it lives.
        if (after > 0) {
            const bool hurt = Request(plaga, 3);
            static int told = 0;
            if (told++ < 3) LOG("ndesu climb: its plaga's damage reaction %s", hurt ? "asked" : "refused");
        }
        LOG("ndesu climb: the blow's plaga hit at (%.0f, %.0f, %.0f), his hand (%.0f, %.0f, %.0f)", point[0], point[1], point[2], hand[0],
            hand[1], hand[2]);
    } else {
        LOG("ndesu climb: no hand joint for the blow's blood");
    }
    LOG("ndesu climb: %s on its plaga %08X: %d -> %d (%d of the climb's %d, its full health %d)", wear ? "the knife's blow" : "the climb carried to its end",
        static_cast<unsigned>(plaga), before, after, c.dealt, c.budget, g_mainPlagaFull);
}

// Its plaga's ground time: held while he is on it, ended once he is down (it gets up).
void ClimbPlagaTimer(uintptr_t body, uint32_t action, float seconds, bool atLeast) {
    uintptr_t actions = 0, object = 0;
    uint8_t phase = 0;
    float timer = 0.0f;
    if ((action != 0x1A && action != 0x1B) || !mem::Read(body + 0x10DC, actions) || !actions || !mem::Read(actions + 4 * action, object) ||
        !object || !mem::Read(object + 0x14, phase) || phase != 2 || !mem::Read(object + 0x20, timer))
        return;
    const float speed = std::max(1.0f, g_speed.load(std::memory_order_relaxed));
    const float value = seconds * 30.0f * speed;
    if (!atLeast || timer < value) mem::Write<float>(object + 0x20, value);
}

void EndClimb(Climb& c, uintptr_t body, uint32_t action, bool giveBack, bool sweep = true) {
    const uintptr_t p1 = actors::Player(0);
    if (sweep && p1 && std::isfinite(c.safe[0])) {  // his collision swept from where he climbed (inside the arena)
        for (const uintptr_t field : { 0x1170u, 0x11D0u })
            mem::SafeWrite(reinterpret_cast<void*>(p1 + field), c.safe, sizeof(c.safe));
    }
    g_climbMotion = 0;
    g_climbBody = 0;
    g_climbOnBack = false;
    g_climbKey = -1;
    if (giveBack && c.native) ClimbSetMotion(body, c.native, c.nativeMode, 20.0f);
    // Chris down: it gets up at once (user, 2026-11-22: "getting down from the Ndesu must stand it up by itself: it stayed on the ground";
    // its ground time of 10 s is to attack it before, held while he is on it): its plaga's timer ended, its own getup (phase 3).
    ClimbPlagaTimer(body, action, 0.0f, false);
    g_climbCameraOff = false;
    LOG("ndesu climb: over (%d blows)%s", c.attacks, giveBack ? ", its own kneel given back" : "");
    c = Climb{};
}

// The blows' speed (both sides' layer 0 speed +0x24): from the mashing rate, kClimbSlowest..kClimbFastest.
void ClimbSpeed(uintptr_t body, uintptr_t p1, float speed) {
    if (body) mem::Write(body + 0x380 + 0x24, speed);
    if (p1) mem::Write(p1 + 0x380 + 0x24, speed);
}
float ClimbMashSpeed() {
    const float rate = g_climbRate.load(std::memory_order_relaxed);  // 3 a second -> 0.58, 10 -> 1.35
    return std::clamp(0.35f + 0.125f * rate, kClimbSlowest, kClimbFastest);
}

// The wrong button on its back (user, 2026-11-22: "it catches Chris and throws him, ending it as in RE4"; 2026-11-23: "record Leon's catch on
// the Gigante's back for when the QTE's key is missed" - RE4 (2005)'s own, MODLOG): the Ndesu plays the Gigante's 91 (kGigaThrow: kneeling,
// it stands, catches him on its back with its right hand, lifts him to 6.8 m and throws him 1.6 m in front of it), Chris Leon's 193 (climb
// list 9, in place), put each frame where Leon is against the Gigante's root, his facing too (kThrowTable, tools/re4_giant.py: one pair,
// 387 frames each). He lands on his back at kThrowLandFrame (his health lost then), lies there and gets up by RE6's getups (the direction
// held); it stands on with RE4's own next motion 81 (kGigaRise), given to its own getup (NdesuGiganteMotion).
#include "features/ndesu_throw_table.inc"
constexpr int kThrowRows = static_cast<int>(sizeof(kThrowTable) / sizeof(kThrowTable[0]));
constexpr float kThrowLandFrame = 176.0f;   // Leon's hips on the ground (RE4's frame 88)
constexpr float kThrowGetupFrame = 290.0f;  // about two seconds on his back
constexpr ULONGLONG kThrowMs = 6400;        // its 387 frames, 60 a second (game time)
constexpr float kThrowCameraMost = 350.0f;  // his camera raised at most this (cm): lifted 6.8 m
std::atomic<uintptr_t> g_riseBody{ 0 };     // its next getup's layer 0 motion becomes RE4's stand (g_riseMotion), once
std::atomic<uint32_t> g_riseMotion{ 0 };
std::atomic<ULONGLONG> g_riseArmedAt{ 0 };

void ClimbWrongDamage(uintptr_t p1) {
    const bool spared = PlayerInfiniteHealth(0) || PlayerInvincible(0);
    int16_t health = 0;
    if (!spared && p1 && mem::Read(p1 + 0x1364, health) && health > 2)
        mem::Write<int16_t>(p1 + 0x1364, static_cast<int16_t>(std::max(2, health - kClimbWrongDamage)));
    LOG("ndesu climb: thrown: %s", spared ? "spared (infinite health / invincible)" : "his health lost");
}

bool ClimbThrow(Climb& c, uintptr_t p1, ULONGLONG now) {
    g_climbOnBack = false;
    g_climbKey = -1;
    ClimbSpeed(c.body, p1, 1.0f);
    // Both sides in step: its own speed option multiplies its frame time (g_speed), so its layer 0 slowed by as much.
    const float boost = g_speed.load(std::memory_order_relaxed);
    if (c.body && boost > 1.0f) mem::Write<float>(c.body + 0x380 + 0x24, 1.0f / boost);
    // Ours made the climb's motion BEFORE it is set: NdesuGiganteMotion drops every other motion on its layer 0 while it climbs (user,
    // 2026-11-23: "Chris played Leon's animation and was thrown, but the Ndesu stayed frozen" - set after, the blow's motion still the
    // climb's, the throw's own SetMotion was dropped).
    const uint32_t motion = GiganteMotion(c.body, kGiga[kGigaThrow].slot);
    const uint32_t before = g_climbMotion.load(std::memory_order_relaxed);
    if (motion) g_climbMotion = motion;
    const bool its = motion && ClimbSetMotion(c.body, motion, c.nativeMode, 8.0f);
    if (!its) g_climbMotion = before;
    const bool his = its && StartNdesuClimbMove(9, c.body);
    LOG("ndesu climb: the wrong button pressed: caught on its back and thrown (RE4): its side %s, Chris's %s", its ? "played" : "refused",
        his ? "queued" : "refused");
    if (!its || !his) return false;
    c.stage = 4;
    c.part = 9;
    c.since = now;
    c.stabbed = false;      // landed
    c.risePending = false;  // got up
    return true;
}

// Game thread, every frame of the fight on foot (NdesuDriverTick).
void ClimbTick(uintptr_t body, uint32_t action, ULONGLONG now) {
    Climb& c = g_climb;
    const uintptr_t p1 = actors::Player(0);
    // Its kneel only (PlagaWait 1B, its main plaga out): 1A lets its small parasites out standing (user, 2026-11-23, arena_crates.cpp).
    const bool kneeling = action == 0x1B;
    // One climb a kneel (user, 2026-11-24: "getting down, while he gets up the climb prompt stays a second and I can climb again at once - but
    // its parasite is not out and it is frozen; once Chris climbs, the prompt must go until it kneels again"): its kneel's climb used, until it
    // leaves its plaga's phases.
    static uintptr_t used = 0;
    if (action != 0x1A && action != 0x1B) used = 0;
    if (c.stage >= 0) used = body;
    if (c.stage < 0) {
        MainPlaga(body);  // found at the fight's start, all full
        // The prompt: on foot by it while it kneels, nothing else going on.
        bool offer = false;
        uint32_t pa = 0xFFFFFFFF;
        float me[3]{}, at[3]{};
        if (g_climbOn.load(std::memory_order_relaxed) && kneeling && used != body && p1 && g_grab.stage < 0 && mem::Read(p1 + 0x10E0, pa) &&
            pa < 0x10 && Place(body, me) && Place(p1, at))
            offer = std::hypot(at[0] - me[0], at[2] - me[2]) <= kClimbReach;
        g_climbOffer = offer;
        if (g_climbAsk.exchange(0) > 0 && offer && g_climbKnife.load(std::memory_order_relaxed)) {
            float facing = 0.0f;
            Facing(body, facing);
            const float off = Wrap(std::atan2(at[0] - me[0], at[2] - me[2]) * 57.29578f - facing);
            const int side = std::fabs(off) <= 45.0f ? 0 : std::fabs(off) >= 135.0f ? 1 : off > 0.0f ? 2 : 3;  // +x (positive) = its left
            c.body = body;
            std::memcpy(c.safe, at, sizeof(at));
            uint16_t native = 0;
            uint8_t mode = 0;
            mem::Read(body + 0x380 + 4, native);
            mem::Read(body + 0x38A, mode);
            c.native = native;
            c.nativeMode = mode;
            // His facing: its own + the start's (written as FacePlayerTowards does).
            const float yaw = (facing + kClimbYaw[side]) / 57.29578f;
            const float quat[4] = { 0.0f, std::sin(yaw * 0.5f), 0.0f, std::cos(yaw * 0.5f) };
            mem::Write(p1 + 0x2A10, yaw);
            mem::Write(p1 + 0x1024, yaw);
            mem::SafeWrite(reinterpret_cast<void*>(p1 + 0x40), quat, sizeof(quat));
            g_climbBody = body;
            g_climbCameraOff = true;
            g_climbOffer = false;
            c.stage = 0;
            MainPlaga(body);
            c.budget = static_cast<int>(static_cast<float>(g_mainPlagaFull) * g_climbShare.load(std::memory_order_relaxed) + 0.5f);
            g_climbKey = g_climbActionOnly.load(std::memory_order_relaxed) ? 0 : static_cast<int>(GetTickCount64() % 3);  // at random
            g_climbMashes = 0;
            g_climbWrong = false;
            LOG("ndesu climb: from its %s (%+.0f deg off its facing, %.1f m)", side == 0 ? "front" : side == 1 ? "back" : side == 2 ? "left" : "right",
                off, std::hypot(at[0] - me[0], at[2] - me[2]) / 100.0f);
            if (!ClimbPlay(c, side, now)) EndClimb(c, body, action, true);
        }
        return;
    }
    g_climbOffer = false;
    g_grabHolder = body;  // no push between them meanwhile (player.cpp)
    if (!kneeling && c.stage != 3) {  // its plaga's time over (or it died) while he was on it: down at once
        LOG("ndesu climb: it left its plaga's time (action %X)", action);
        StartNdesuClimbMove(8, body);
        EndClimb(c, body, action, false);
        return;
    }
    if (c.stage != 3) ClimbPlagaTimer(body, action, kPlagaDownSeconds, true);  // held on the ground while he is on it
    if (!p1) return;
    uint32_t pa = 0, his = 0;
    float frame = 0.0f;
    const bool moving = mem::Read(p1 + 0x10E0, pa) && pa == 0x81 && mem::Read(p1 + 0x398, frame);
    // His part playing (the part just asked starts at the next render frame: until then the last one's frames are not this one's).
    const uint32_t want = c.part >= 0 ? ClimbMotion(static_cast<uint16_t>(c.part), true) : 0;
    const bool ours = moving && want && mem::Read(p1 + 0x384, his) && (his & 0xFFFF) == (want & 0xFFFF);
    // His place from its root by the pair (without collision), his camera raised to him.
    float me[3]{}, at[3]{}, facing = 0.0f;
    if (ours && Place(body, me) && Place(p1, at) && Facing(body, facing)) {
        float dx = 0.0f, dz = 0.0f, hy = 0.0f;
        if (c.part == 9) {  // caught and thrown (ClimbThrow): RE4's pair, his facing too
            const float row = std::clamp(frame / static_cast<float>(kThrowTableStep), 0.0f, static_cast<float>(kThrowRows - 1));
            const int r0 = static_cast<int>(row), r1 = std::min(r0 + 1, kThrowRows - 1);
            const float t = row - static_cast<float>(r0);
            dx = kThrowTable[r0][0] + (kThrowTable[r1][0] - kThrowTable[r0][0]) * t;
            dz = kThrowTable[r0][1] + (kThrowTable[r1][1] - kThrowTable[r0][1]) * t;
            const float turn = kThrowTable[r0][2] + Wrap(kThrowTable[r1][2] - kThrowTable[r0][2]) * t;
            hy = std::min(kThrowCameraMost + 100.0f, kThrowTable[r0][3] + (kThrowTable[r1][3] - kThrowTable[r0][3]) * t);
            const float yaw = (facing + turn) / 57.29578f;  // written as at the climb's start (FacePlayerTowards)
            const float quat[4] = { 0.0f, std::sin(yaw * 0.5f), 0.0f, std::cos(yaw * 0.5f) };
            if (std::isfinite(yaw)) {
                mem::Write(p1 + 0x2A10, yaw);
                mem::Write(p1 + 0x1024, yaw);
                mem::SafeWrite(reinterpret_cast<void*>(p1 + 0x40), quat, sizeof(quat));
            }
        } else {
            const GrabTable& table = kClimbTables[c.part];
            const float row = std::clamp(frame / kGrabTableStep, 0.0f, static_cast<float>(table.count - 1));
            const int r0 = static_cast<int>(row), r1 = std::min(r0 + 1, table.count - 1);
            const float t = row - static_cast<float>(r0);
            dx = table.rows[r0][0] + (table.rows[r1][0] - table.rows[r0][0]) * t;
            dz = table.rows[r0][2] + (table.rows[r1][2] - table.rows[r0][2]) * t;
            hy = table.rows[r0][1] + (table.rows[r1][1] - table.rows[r0][1]) * t;
        }
        const float yaw = facing / 57.29578f;
        float placed[3] = { me[0] + std::cos(yaw) * dx + std::sin(yaw) * dz, at[1], me[2] - std::sin(yaw) * dx + std::cos(yaw) * dz };
        float his = 0.0f;
        if ((c.stage == 1 || c.stage == 2) && Facing(p1, his)) {
            placed[0] += std::sin(his / 57.29578f) * kClimbCloser;
            placed[2] += std::cos(his / 57.29578f) * kClimbCloser;
        }
        if (std::isfinite(placed[0]) && std::isfinite(placed[2]))
            for (const uintptr_t field : { 0x30u, 0x1170u, 0x11D0u })
                mem::SafeWrite(reinterpret_cast<void*>(p1 + field), placed, sizeof(placed));
        g_grabCameraRaise.store(std::max(0.0f, hy - 100.0f), std::memory_order_relaxed);
    }
    const int frames = c.part == 9 ? kGiga[kGigaThrow].frames : kGiga[kClimbGigaFirst + c.part].frames;
    const bool knife = g_climbKnife.load(std::memory_order_relaxed);
    switch (c.stage) {
        case 0:  // climbing up; on its back its blows at once, slow without mashing (user, 2026-11-22: "even without pressing Chris must
                 // strike, very slowly: six blows at least, unless thrown off by the wrong button"; his idle on its back stood him on the
                 // ground besides: its motion has no height)
            if (ours && frame >= std::min(kClimbOnTop, static_cast<float>(frames - 4))) {
                c.stage = 2;
                c.topUntil = now + kClimbTopMs;
                g_climbOnBackAt = GetTickCount64();
                g_climbOnBack = true;
                ++c.attacks;
                ClimbPlay(c, ClimbBlowPart(c.attacks), now);
            }
            break;
        case 1:  // on its back: the first press of the QTE's button starts the blows
            if (g_climbWrong.exchange(false)) {  // the wrong button first: caught and thrown (RE4), else down with his health lost
                if (ClimbThrow(c, p1, now)) break;
                ClimbWrongDamage(p1);
                ClimbSpeed(body, p1, 1.0f);
                g_climbOnBack = false;
                g_climbKey = -1;
                c.stage = 3;
                ClimbPlay(c, 8, now);
                break;
            }
            if (now >= c.topUntil || !knife || c.attacks >= kClimbBlows) {
                LOG("ndesu climb: %s: he gets down (%d of %d blows)", !knife ? "the knife broke" : c.attacks >= kClimbBlows ? "the most blows struck"
                    : "his time on it over", c.attacks, kClimbBlows);
                g_climbOnBack = false;
                g_climbKey = -1;
                c.stage = 3;
                ClimbPlay(c, 8, now);
            } else if (g_climbMashes.exchange(0) > 0) {
                c.stage = 2;
                ++c.attacks;
                ClimbPlay(c, 5 + (c.attacks - 1) % 3, now);
            }
            break;
        case 2: {  // a blow
            if (g_climbWrong.exchange(false)) {  // the wrong button first: caught and thrown (RE4), else down with his health lost
                if (ClimbThrow(c, p1, now)) break;
                ClimbWrongDamage(p1);
                ClimbSpeed(body, p1, 1.0f);
                g_climbOnBack = false;
                g_climbKey = -1;
                c.stage = 3;
                ClimbPlay(c, 8, now);
                break;
            }
            const float stab = kClimbStabFrame[(c.part - 5) % 3];
            if (ours && !c.stabbed && frame >= stab) {
                c.stabbed = true;
                StabPlaga(c);
            }
            g_climbMashes.store(0, std::memory_order_relaxed);
            ClimbSpeed(body, p1, ClimbMashSpeed());  // the mashing's pace
            // The next blow at once (no idle), until the most blows, the knife broken or its time over.
            const float chain = ClimbChainFrame(c.part);
            if (ours && c.stabbed && frame >= chain && knife && c.attacks < kClimbBlows && now < c.topUntil) {
                ++c.attacks;
                ClimbPlay(c, ClimbBlowPart(c.attacks), now);
            } else if ((ours && c.stabbed && frame >= chain) || (!ours && now - c.since > 1500)) {
                ClimbSpeed(body, p1, 1.0f);
                LOG("ndesu climb: %s after %d blows: he gets down", !knife ? "the knife broke" : c.attacks >= kClimbBlows ? "the most blows struck"
                    : "his time on it over", c.attacks);
                g_climbOnBack = false;
                g_climbKey = -1;
                c.stage = 3;
                ClimbPlay(c, 8, now);
            }
            break;
        }
        case 4:  // caught on its back and thrown (ClimbThrow): his health lost at his landing, RE6's getup, then its stand
            if (ours && !c.stabbed && frame >= kThrowLandFrame) {
                c.stabbed = true;
                ClimbWrongDamage(p1);
            }
            if (!c.risePending && ((ours && frame >= kThrowGetupFrame) || (!ours && now - c.since > 1500))) {
                c.risePending = true;
                if (!c.stabbed) {
                    c.stabbed = true;
                    ClimbWrongDamage(p1);
                }
                if (std::isfinite(c.safe[0]))  // his collision swept from where he climbed (inside the arena)
                    for (const uintptr_t field : { 0x1170u, 0x11D0u })
                        mem::SafeWrite(reinterpret_cast<void*>(p1 + field), c.safe, sizeof(c.safe));
                g_grabCameraRaise.store(0.0f, std::memory_order_relaxed);
                const bool up = StartGroundGetup(p1);
                LOG("ndesu climb: thrown: up from his back at frame %.0f (%s)", ours ? frame : -1.0f, up ? "RE6's getup" : "no getup");
            }
            if (now - c.since >= kThrowMs) {
                // Its stand: RE4's own next motion after the throw (81) given to its own getup (NdesuGiganteMotion), its speed its own again.
                const uint32_t rise = GiganteMotion(body, kGiga[kGigaRise].slot);
                if (rise) {
                    g_riseMotion = rise;
                    g_riseArmedAt = GetTickCount64();
                    g_riseBody = body;
                }
                mem::Write<float>(body + 0x380 + 0x24, 1.0f);
                LOG("ndesu climb: thrown: its catch over, its getup as RE4's stand (%X)", rise);
                EndClimb(c, body, action, false, false);
            }
            break;
        case 3:  // getting down (261 frames), its own getup from kClimbRiseFrame
            if (c.risePending && ((ours && frame >= kClimbRiseFrame) || (!ours && now - c.since > 1500))) {
                c.risePending = false;
                ClimbPlagaTimer(body, action, 0.0f, false);
                LOG("ndesu climb: its own getup at his descent's frame %.0f", frame);
            }
            if ((ours && frame >= 257.0f) || (!ours && now - c.since > 1500)) EndClimb(c, body, action, false);
            break;
    }
}

void HoldPlagaDown(uintptr_t body, uint32_t action) {
    if (action != 0x1A && action != 0x1B) {
        if (g.plagaHeld) {
            const ULONGLONG now = GetTickCount64();
            LOG("ndesu driver: its plaga phase over (now action %X): %.1f s after its timer was set, %.1f s after the cutscene", action,
                (now - g_plagaHeldAt) / 1000.0f, g_plagaCutsceneEnd ? (now - g_plagaCutsceneEnd) / 1000.0f : -1.0f);
        }
        g.plagaHeld = false;
        g_plagaCutsceneEnd = 0;
        return;
    }
    uintptr_t actions = 0, object = 0;
    uint8_t phase = 0;
    float timer = 0.0f;
    if (!mem::Read(body + 0x10DC, actions) || !actions || !mem::Read(actions + 4 * action, object) || !object ||
        !mem::Read(object + 0x14, phase) || phase != 2 || !mem::Read(object + 0x20, timer))
        return;
    const float speed = std::max(1.0f, g_speed.load(std::memory_order_relaxed));
    const float hold = kPlagaDownSeconds * 30.0f * speed;
    const bool cutscene = CutsceneCamera();
    if (!g.plagaHeld || cutscene) {
        if (timer < hold) mem::Write<float>(object + 0x20, hold);
        if (!g.plagaHeld) {
            LOG("ndesu driver: its plaga out (action %X): %.0f s on the ground (timer %.0f -> %.0f)%s", action, kPlagaDownSeconds, timer, hold,
                cutscene ? ", counted from the cutscene's end" : "");
            g_plagaHeldAt = GetTickCount64();
        }
        g.plagaHeld = true;
    } else if (!g_plagaCutsceneEnd) {
        g_plagaCutsceneEnd = GetTickCount64();
        LOG("ndesu driver: its plaga's ground time counts down from %.0f (the cutscene over or none)", timer);
    }
}

uintptr_t FindBody() {
    for (const uintptr_t e : actors::Enemies()) {
        const char* name = UnitClassName(e);
        if (name && std::strcmp(name, "uEm45") == 0) return e;
    }
    return 0;
}

void Ask(uintptr_t body, uint32_t action, const char* why, int player, float distance, float off) {
    const bool ok = Request(body, action);
    g.asked = action;
    g.askedAt = DriverNow();
    LOG("ndesu driver: player %d at %.1f m, %+.0f deg off its facing -> action %X (%s): %s", player + 1, distance / 100.0f, off, action,
        why, ok ? "asked" : "refused");
}

// Its yaw turned by `degrees` (rotation quaternion +0x40, x y z w; a yaw about the vertical axis multiplied on the left).
void TurnBy(uintptr_t unit, float degrees) {
    float q[4]{};
    if (!mem::SafeRead(reinterpret_cast<void*>(unit + 0x40), q, sizeof(q))) return;
    const float half = degrees * 0.5f / 57.29578f, s = std::sin(half), c = std::cos(half);
    // (0, s, 0, c) * (x, y, z, w)
    const float r[4] = { c * q[0] + s * q[2], c * q[1] + s * q[3], c * q[2] - s * q[0], c * q[3] - s * q[1] };
    const float n = std::sqrt(r[0] * r[0] + r[1] * r[1] + r[2] * r[2] + r[3] * r[3]);
    if (n < 0.5f) return;
    const float out[4] = { r[0] / n, r[1] / n, r[2] / n, r[3] / n };
    mem::SafeWrite(reinterpret_cast<void*>(unit + 0x40), out, sizeof(out));
}
}  // namespace

// inventory.cpp's NdesuOnFootTick (game thread, every frame): onFoot = room 0x6F with player 1 on no turret.
// The remake's charge as its own Tackle (see g_tackleSwapBody); false if its motions are missing (the native one then).
bool AskGiganteCharge(uintptr_t body, ULONGLONG now, int target, float best, float off) {
    const uint32_t start = GiganteMotion(body, kGiga[kGigaCharge].slot), run = GiganteMotion(body, kGiga[kGigaCharge + 1].slot),
                   end = GiganteMotion(body, kGiga[kGigaCharge + 2].slot);
    if (!start || !run || !end || !EnsureSetMotionHook()) return false;
    g_tackleOurs[0] = start;
    g_tackleOurs[1] = run;
    g_tackleOurs[2] = end;
    g_tackleSeen = false;
    g_tackleSwapAt = now;
    g_tackleSwapBody = body;
    g_gigaShown = ((g_gigaShown.load() >> 8) + 1) << 8 | kGigaCharge;
    Ask(body, kTackle, "the Gigante's charge (its own Tackle)", target, best, off);
    return true;
}

// Its charge's whole body armed (user, 2026-11-24: "the Ndesu's charge did me no damage - can its whole body be a hit zone during this
// attack?"): its Tackle arms its head alone (shape 26, attack 000F0005 mask 2F: its run loop's events; logged) and the remake's run carries
// its head elsewhere. In its run loop (the Tackle's phase 2) every attack shape of it on with that attack - shins / feet 15-18, arms 20-25,
// head 26 - armed again every frame (the game turns them off between frames), off after. Not the 200 cm one without a bone (27): with it
// the run braked at once (the Tackle's update VA 0x8E3601 brakes as soon as its last hit [body + 0x12B0] is a live unit - any unit).
constexpr uint32_t kChargeShapes[] = { 15, 16, 17, 18, 20, 21, 22, 23, 24, 25, 26 };
bool g_chargeBodyArmed = false;
void ArmChargeBody(uintptr_t body, bool on) {
    if (!g_setShape) return;
    for (const uint32_t shape : kChargeShapes) {
        __try {
            g_setShape(reinterpret_cast<void*>(body + 0x1290), nullptr, shape, on ? 1u : 0u, on ? 0x000F0005u : 0xFFFFFFFFu, on ? 0x2Fu : 0u);
        } __except (EXCEPTION_EXECUTE_HANDLER) {
        }
    }
}

void NdesuDriverTick(bool onFoot) {
    if (!onFoot || !actors::InGame()) {
        if (g_boosted) {
            SetUnitTimeBoost(0, 1.0f);
            g_boosted = 0;
            g_boostedBy = 0.0f;
        }
        if (g.body) {
            LOG("ndesu driver: off");
            if (actors::InGame()) WidenKick(g.body, false);
        }
        if (g_giga.playing >= 0 && actors::InGame()) {
            WidenHands(g_giga.body, false);
            KickOnRightLeg(g_giga.body, false);
        }
        g_giga = Giga{};
        g_grab = Grab{};
        g_grabInputWanted = false;
        g_grabHolder = 0;
        g_grabCameraRaise = 0.0f;
        g_onFootFight = false;
        g_powerBody = 0;
        SuppressTrainerHud(false);
        SetNdesuGrabPrompts(-1.0f, false);
        g = Driver{};
        g_steerBody = 0;
        g_shapeBody = 0;
        return;
    }
    const ULONGLONG now = DriverNow();
    if (!g.body || now >= g.findAt) {
        const uintptr_t body = FindBody();
        if (body != g.body) {
            LOG("ndesu driver: %s (body %08X)", body ? "on" : "no Ndesu", static_cast<unsigned>(body));
            g = Driver{ .body = body };
            g_shapeOn = 0;
            if (body && EnsureSetShapeHook()) g_shapeBody = body;  // research: which shapes its blows arm
        }
        WidenKick(body, true);  // once a second: the shapes found again after a reload of the checkpoint
        g.findAt = now + 1000;
    }
    const uintptr_t body = g.body;
    g_onFootFight = body != 0;
    g_powerBody = body;
    // Its cutscenes lay the game's HUD out as in co-op (user, 2026-11-22: "on the first kneel the HUD changes as in co-op, the stamina and
    // the trainer's other pieces are misplaced, even the pause menu"): the trainer's HUD hidden while the animation camera runs.
    SuppressTrainerHud(body && CutsceneCamera() && g_climb.stage < 0);
    const float speed = g_speed.load(std::memory_order_relaxed);
    if (body && speed > 1.0f ? (g_boosted != body || g_boostedBy != speed) : g_boosted != 0) {
        const bool on = body && speed > 1.0f;
        SetUnitTimeBoost(on ? body : 0, on ? speed : 1.0f);
        g_boosted = on ? body : 0;
        g_boostedBy = on ? speed : 0.0f;
        LOG("ndesu driver: its speed x%.2f", on ? speed : 1.0f);
    }
    uint32_t action = 0xFFFFFFFF;
    float facing = 0.0f, at[3]{};
    if (!body || !mem::Read(body + 0x10E0, action) || !Facing(body, facing) || !Place(body, at)) return;
    // Player 1's place kept finite (2026-11-22: the grab's first version left it NaN - a black screen, a door's prompt shown everywhere,
    // its press crashed the game): put back where it last was finite.
    if (const uintptr_t p1 = actors::Player(0)) {
        static float lastGood[3]{};
        static bool haveGood = false;
        float at[3]{};
        if (mem::SafeRead(reinterpret_cast<void*>(p1 + 0x30), at, sizeof(at))) {
            if (std::isfinite(at[0]) && std::isfinite(at[1]) && std::isfinite(at[2])) {
                std::memcpy(lastGood, at, sizeof(at));
                haveGood = true;
            } else if (haveGood) {
                mem::SafeWrite(reinterpret_cast<void*>(p1 + 0x30), lastGood, sizeof(lastGood));
                LOG("ndesu driver: player 1's place not finite: put back at (%.0f %.0f %.0f)", lastGood[0], lastGood[1], lastGood[2]);
            }
        }
    }
    if (g_giga.body == body) GigaTick(body, action, now);  // the Gigante's move playing: its blows armed
    GrabTick(body, now);                                   // its grab: player 1 held in its hand
    HoldPlagaDown(body, action);                           // its plaga out: on the ground as long as on the truck
    ClimbTick(body, action, now);                          // the climb on its plaga while it kneels
    if (g_climb.stage >= 0) return;
    // Nothing of its own while it holds him (2026-11-22: the hold's end left it waiting a frame, the walk asked here took the eaten's place:
    // its side never started, Chris died alone in the air).
    if (g_grab.stage >= 0 && g_grab.body == body) return;

    // A Turn asked: its rotation measured when it ends (the first time each plays: logged).
    if (g.turning >= 0) {
        const uint32_t turnAction = kTurnFirst + static_cast<uint32_t>(g.turning);
        if (action == turnAction) {
            g.turnBegun = true;
        } else if (g.turnBegun || now > g.nextAsk + 1500) {
            if (g.turnBegun) {
                const float turned = Wrap(facing - g.turnStart);
                if (!g.measured[g.turning] || std::fabs(turned - g.turns[g.turning]) > 20.0f)
                    LOG("ndesu driver: its Turn %X turned %+.0f deg", turnAction, turned);
                g.turns[g.turning] = turned;
                g.measured[g.turning] = true;
                // Turns 8 and 9 mirror each other (2026-11-21: 8 measured -90 while 9 was guessed -90 too: a +89 asked Turn A).
                const int other = g.turning == 0 ? 1 : g.turning == 1 ? 0 : -1;
                if (other >= 0 && !g.measured[other]) g.turns[other] = -turned;
            }
            g.turning = -1;
            g.turnBegun = false;
        }
    }
    // Its blows throw the players (user, 2026-11-21: "if the giant's blows could throw Chris it would be cool: it is not credible that
    // its blows hardly make him react"): a player who starts a reaction (0x85 the flinch .. 0x8C knock_down_2) from its own blow gets
    // the fall that suits the blow instead. The falls pick their motion and turn him from the hit's source P+0x2E00 / 2E04 / 2E08
    // (blow_s: VA 0xC86240 state 0 -> VA 0xC777B0(player, turn 1): v = his place - P+0x2E00, motion pl00damage 4 with him turned along v
    // or 5 turned the other way; blow_l: VA 0xC778E0 the same way). The game writes it at each hit from the hit's data (VA 0xB7BCC9:
    // [hit + 0..8]). User, 2026-11-22: with the Ndesu's place written there the falls came inverted ("from the front he plays the fall
    // from behind and from behind the fall from the front"; from behind he got up with get_up_front 0x97, the getup on his back), so the
    // point written is the Ndesu's place mirrored through him (the game's fall then is the one for a blow from where the Ndesu stands).
    for (int i = 0; i < 2; ++i) {
        const uintptr_t p = actors::Player(i);
        uint32_t pa = 0xFFFFFFFF;
        if (!p || !mem::Read(p + 0x10E0, pa)) continue;
        const uint32_t was = g.playerAction[i];
        g.playerAction[i] = pa;
        const bool hitting = (action >= 0xB && action <= 0x16) || action == kTackle;
        // A fresh reaction only (not a fall's own next steps, nor the fall asked here starting).
        if (pa < 0x85 || pa > 0x8C || pa == was || (was >= 0x86 && was <= 0x8C) || !hitting) continue;
        // Only its own blows (user, 2026-11-22: "even the Majini at the arena's side throw me when their crossbow bolt hits me"): the
        // player's hit record [P+0x129C] (player.cpp's hit log) from the Ndesu's body.
        uintptr_t hitRecord = 0;
        const uintptr_t attacker = mem::Read(p + 0x129C, hitRecord) && hitRecord ? HitAttacker(hitRecord) : 0;
        if (attacker != body) {
            LOG("ndesu driver: player %d reacted (%X) while it attacked, but from %08X (%s): no throw", i + 1, pa,
                static_cast<unsigned>(attacker), attacker ? (UnitClassName(attacker) ? UnitClassName(attacker) : "?") : "-");
            continue;
        }
        float pp[3]{}, pf[2]{}, native[3]{};
        if (!Place(p, pp) || !mem::Read(p + 0xC0, pf[0]) || !mem::Read(p + 0xC8, pf[1])) continue;
        mem::SafeRead(reinterpret_cast<void*>(p + 0x2E00), native, sizeof(native));
        const float facingP = std::atan2(pf[0], pf[1]) * 57.29578f;
        const float bearingNdesu = std::atan2(at[0] - pp[0], at[2] - pp[2]) * 57.29578f;
        const float toNdesu = Wrap(bearingNdesu - facingP);
        // Research: where the game's own source point stood for this hit, against the Ndesu's bearing.
        const float nativeDist = std::sqrt((native[0] - pp[0]) * (native[0] - pp[0]) + (native[2] - pp[2]) * (native[2] - pp[2]));
        const float nativeOff = Wrap(std::atan2(native[0] - pp[0], native[2] - pp[2]) * 57.29578f - bearingNdesu);
        // Each blow its own fall (user, 2026-11-22: "the spin does not suit the kick and the slam: for the slam Chris's fall facing the
        // Executioner's slam, for the kick the straight fall backwards"): kick B -> blow_s 0x86 (pl00damage 4 / 5 by the source; user-seen:
        // "for the kick the fall is right", its direction too), the swing and the charge -> blow_l 0x89 (0x0C / 0x0D, the spin), the slam D
        // -> knock_down_2 0x8C (pl00damage 0x13; knock_down 0x8B plays 0x0F, user: "the one after the parasite's bite", not the slam's;
        // wesker_blow 0xAF plays blow_s's 4).
        // The Gigante's moves (played as its slam) throw as the kick (user, 2026-11-22: "when they hit they play the slam's reaction:
        // rather the kick's").
        const bool gigante = g_giga.playing >= 0 && g_giga.body == body;
        // Its hold_start catching player 1: the grab instead of a throw.
        if (gigante && i == 0 && kGiga[g_giga.playing].catchFrom >= 0 && g_grab.stage < 0) {
            LOG("ndesu grab: its hand caught player 1 (his reaction %X)", pa);
            StartGrabStage(body, 0, now);
            continue;
        }
        const uint32_t blow = gigante ? 0x86u : action == kSlam ? 0x8Cu : action == 0xB ? 0x86u : 0x89u;
        const bool behind = std::fabs(toNdesu) > 90.0f;
        if (pa == blow) {
            if (was != 0x85) LOG("ndesu driver: its action %X hit player %d (it %+.0f deg off his facing): his own reaction %X kept (the game's source %.0f cm "
                "away, %+.0f deg off the Ndesu's bearing)", action, i + 1, toNdesu, pa, nativeDist, nativeOff);
            continue;
        }
        const float source[3] = { 2.0f * pp[0] - at[0], pp[1], 2.0f * pp[2] - at[2] };
        mem::SafeWrite(reinterpret_cast<void*>(p + 0x2E00), source, sizeof(source));
        uintptr_t vtable = 0, fn = 0;
        bool asked = false;
        if (mem::Read(p, vtable) && mem::Read(vtable + 0xDC, fn) && fn) {
            __try {
                asked = reinterpret_cast<bool(__fastcall*)(void*, void*, int, int, int, int, int)>(fn)(
                    reinterpret_cast<void*>(p), nullptr, static_cast<int>(blow), 0, 0, -1, 0);
            } __except (EXCEPTION_EXECUTE_HANDLER) {
            }
        }
        LOG("ndesu driver: its action %X hit player %d (it %+.0f deg off his facing: %s): his reaction %X -> blow-off %X %s (the game's "
            "source %.0f cm away, %+.0f deg off the Ndesu's bearing)", action, i + 1, toNdesu, behind ? "from behind" : "from the front", pa,
            blow, asked ? "asked" : "refused", nativeDist, nativeOff);
    }
    // The kick's research log (B): at its end, one line.
    {
        const uintptr_t p1 = actors::Player(0);
        float p1At[3]{};
        int16_t health = 0;
        uint32_t p1Action = 0;
        if (p1 && Place(p1, p1At) && mem::Read(p1 + 0x1364, health) && mem::Read(p1 + 0x10E0, p1Action)) {
            if (action == 0xB) {
                if (!g.kicking) {
                    g.kicking = true;
                    g.kickStart = std::hypot(p1At[0] - at[0], p1At[2] - at[2]);
                    g.kickNearest = 1e9f;
                    g.kickJoint = -1;
                    g.kickHealth = health;
                    g.kickWorstAction = p1Action;
                }
                for (const uint8_t j : { uint8_t{ 20 }, uint8_t{ 21 }, uint8_t{ 24 }, uint8_t{ 25 } }) {
                    float w[3]{};
                    if (!JointWorldById(body, j, w)) continue;
                    const float d = std::hypot(w[0] - p1At[0], w[2] - p1At[2]);
                    if (d < g.kickNearest) {
                        g.kickNearest = d;
                        g.kickNearestY = w[1] - p1At[1];
                        g.kickJoint = j;
                    }
                }
                if (p1Action != g.kickWorstAction && p1Action >= 0x80) g.kickWorstAction = p1Action;
            } else if (g.kicking) {
                g.kicking = false;
                LOG("ndesu driver: kick research: begun at %.1f m, its foot (joint %d) came within %.0f cm of player 1 at %.0f cm up; his "
                    "health %d -> %d, his action then %X", g.kickStart / 100.0f, g.kickJoint, g.kickNearest, g.kickNearestY, g.kickHealth,
                    health, g.kickWorstAction);
            }
        }
    }
    const float dt = g.lastTick ? std::min(0.1f, (now - g.lastTick) / 1000.0f) : 0.0f;
    g.lastTick = now;
    const uint32_t previous = g.lastAction;
    g.lastAction = action;

    // The nearest player on foot and alive (the AI partner too: user, 2026-11-22, "not necessarily player 1"), but a player the options spare
    // ("Ne pas attaquer le joueur 1 / 2") only when both are (user: "player 1 alone when 'do not attack player 2' is on" - it attacked Sheva
    // near it while he stood far). The option itself, not its field P+0x1BB4: the game writes it too (2026-11-22: player 1 getting up, both
    // read spared, Sheva attacked again).
    int target = -1;
    float best = 1e9f, to[3]{};
    const bool spared[2] = { EnemiesSparePlayer(0), EnemiesSparePlayer(1) };
    const bool bothSpared = spared[0] && spared[1];
    for (int i = 0; i < 2; ++i) {
        if (spared[i] && !bothSpared) continue;
        const uintptr_t p = actors::Player(i);
        uintptr_t parent = 1;
        int16_t health = 0;
        float pp[3]{};
        if (!p || !mem::Read(p + 0x18, parent) || parent || !mem::Read(p + 0x1364, health) || health <= 0 || !Place(p, pp)) continue;
        const float d = std::hypot(pp[0] - at[0], pp[2] - at[2]);
        if (d < best) {
            best = d;
            target = i;
            std::memcpy(to, pp, sizeof(to));
        }
    }
    if (target < 0) {
        g_steerBody = 0;
        return;
    }
    const float off = Wrap(std::atan2(to[0] - at[0], to[2] - at[2]) * 57.29578f - facing);
    // Its charge aims while it winds up, then runs straight (user, 2026-11-21: "it keeps following the players even when I step aside:
    // free the target during the charge so it goes straight once its aim is ready"): the Tackle's phase, byte +0x14 of its action
    // object (VA 0x8E34A0: 0 its wind-up, motion 0x42; 1 on, the run 0x32...), from 1 on a point 50 m ahead along its facing then.
    if (action == kTackle) {
        uintptr_t actions = 0, tackle = 0;
        uint8_t phase = 0;
        const bool read = mem::Read(body + 0x10DC, actions) && actions && mem::Read(actions + 4 * kTackle, tackle) && tackle &&
                          mem::Read(tackle + 0x14, phase);
        // Locked from its run's loop (phase 2) on: it keeps tracking through its run's start, its first steps (user, 2026-11-21: "too easy
        // to dodge: keep it locked on the player for the first two steps of its charge, then free it").
        // Its phase byte is the last charge's until this one's init runs (user, 2026-11-24: "it missed me though I took it head on" -
        // phase 3 read at the ask: locked straight ahead before its wind-up could aim): locked only once this charge's phase 0 / 1 was seen.
        if (read && phase < 2) g.chargeSawStart = true;
        if (!g.chargeLocked && g.chargeSawStart && read && phase >= 2) {
            const float yaw = facing / 57.29578f;
            g.chargePoint[0] = at[0] + std::sin(yaw) * 5000.0f;
            g.chargePoint[1] = at[1];
            g.chargePoint[2] = at[2] + std::cos(yaw) * 5000.0f;
            g.chargeLocked = true;
            // Its run ends with its own brake (phase 2: its timer +0x20 of the action object, 150 = 5 s from the init VA 0x8E5414,
            // counted down; at 0, a unit met or a player dead: motion 0x34, phase 3). User, 2026-11-21: "it stays long against the
            // wall, looping" - held 0.5 s without going on (a wall), its timer is put to 0 ("do not stop it 3 m past its target, the
            // half second without going on is a better safety": its full run otherwise).
            std::memcpy(g.chargeFrom, at, sizeof(g.chargeFrom));
            g.chargeDir[0] = std::sin(yaw);
            g.chargeDir[1] = std::cos(yaw);
            g.chargeReach = std::max(500.0f, (to[0] - at[0]) * g.chargeDir[0] + (to[2] - at[2]) * g.chargeDir[1] + 300.0f);
            g.chargeStopped = false;
            g.chargeBest = 0.0f;
            g.chargeBestAt = now;
            LOG("ndesu driver: its charge runs straight (facing %.0f, player %d %+.0f deg off, %.1f m to run)", facing, target + 1, off,
                g.chargeReach / 100.0f);
        }
        if (g.chargeLocked && !g.chargeStopped && read && phase == 2) {
            const float ran = (at[0] - g.chargeFrom[0]) * g.chargeDir[0] + (at[2] - g.chargeFrom[2]) * g.chargeDir[1];
            if (ran > g.chargeBest + 20.0f) {
                g.chargeBest = ran;
                g.chargeBestAt = now;
            }
            if (now - g.chargeBestAt > 500) {
                mem::Write<float>(tackle + 0x20, 0.0f);
                g.chargeStopped = true;
                LOG("ndesu driver: its charge stopped after %.1f m (blocked)", ran / 100.0f);
            }
        } else if (g.chargeLocked && phase < 2) {
            g.chargeBestAt = now;  // the run's start: its progress counted from phase 2
        }
    } else {
        g.chargeLocked = false;
        g.chargeSawStart = false;
    }
    // Walked to its pole (FindPole), then its Pillar there; its steering point on the pole, nothing else asked meanwhile.
    if (g.poleWalk) {
        float pp[3]{};
        if (FindPole(body) != g.poleWalk || !Place(g.poleWalk, pp) || now >= g.poleWalkUntil || g.pole) {
            LOG("ndesu driver: its walk to a pole given up (%s)", now >= g.poleWalkUntil ? "15 s" : g.pole ? "a pole in hand" : "that pole gone");
            g.poleWalk = 0;
        } else {
            const float d = std::hypot(pp[0] - at[0], pp[2] - at[2]);
            const float poff = Wrap(std::atan2(pp[0] - at[0], pp[2] - at[2]) * 57.29578f - facing);
            if (d <= kPillarReach) {
                LOG("ndesu driver: at its pole %08X (%.1f m, %+.0f deg): its Pillar", static_cast<unsigned>(g.poleWalk), d / 100.0f, poff);
                g.poleWalk = 0;
                g.nextAsk = now + 1000;
                Ask(body, kPillar, "tear the pole out", target, best, off);
                return;
            }
            std::memcpy(g_steerAt, pp, sizeof(g_steerAt));
            if (EnsureSteerHook()) {
                g_steerBody = body;
                mem::SafeWrite(reinterpret_cast<void*>(body + 0x1B80), pp, sizeof(pp));
            }
            if (action <= kMoveLast && action != kMoveForward && now >= g.nextAsk) {
                g.nextAsk = now + 600;
                Ask(body, kMoveForward, "walk to its pole", target, d, poff);
            }
            return;
        }
    }
    // Its errands: its Move 5 / 7 (its own or asked from afar, kFar) left to it with its own steering point for 10 s, until its Pickup /
    // Pillar (left to it too: action > kMoveLast); its pole in hand once its Pillar played 3 s.
    if ((action == kRockMove || action == kPoleMove) && g.errand != action && action != previous) {
        g.errand = action;
        g.errandUntil = now + 10000;
        g.errandLogAt = 0;
        LOG("ndesu driver: its errand to %s (its Move %X, %s): left to it", action == kRockMove ? "a rock" : "a pole", action,
            action == g.asked && now - g.askedAt < 3000 ? "asked" : "its own");
    }
    if (g.errand) {
        if (action == kPickup || action == kPickup2 || action == kPillar) {
            LOG("ndesu driver: its errand reached: action %X at (%.0f, %.0f)", action, at[0], at[2]);
            g.errand = 0;
        } else if (action != g.errand || now >= g.errandUntil) {
            LOG("ndesu driver: its errand %X over without its pickup / pillar (action %X, %s) at (%.0f, %.0f)", g.errand, action,
                now >= g.errandUntil ? "10 s" : "another action", at[0], at[2]);
            g.errand = 0;
        } else {
            if (now >= g.errandLogAt) {
                g.errandLogAt = now + 1000;
                float aim[3]{};
                mem::SafeRead(reinterpret_cast<void*>(body + 0x1B80), aim, sizeof(aim));
                LOG("ndesu driver: errand %X: at (%.0f, %.0f), its point (%.0f, %.0f)", g.errand, at[0], at[2], aim[0], aim[2]);
            }
            g_steerBody = 0;  // its own point
            return;
        }
    }
    {  // its charge's run loop: its whole body armed (ArmChargeBody)
        uintptr_t actions = 0, tackle = 0;
        uint8_t phase = 0;
        // From its run's start (phase 1: the remake's run plays there at full speed - user, 2026-11-24: "it missed me though I took it head
        // on": 20 m run in phase 1 unarmed) to its brake (3).
        const bool run = action == kTackle && mem::Read(body + 0x10DC, actions) && actions && mem::Read(actions + 4 * kTackle, tackle) && tackle &&
                         mem::Read(tackle + 0x14, phase) && (phase == 1 || phase == 2) && g.chargeSawStart;
        if ((run || g_chargeBodyArmed) && EnsureSetShapeHook()) {
            ArmChargeBody(body, run);
            if (run != g_chargeBodyArmed) LOG("ndesu driver: its charge's whole body %s", run ? "armed" : "disarmed");
            g_chargeBodyArmed = run;
        }
        // Its run braked by its first hit, any unit (user, 2026-11-24: the run lasted one frame once its limbs were armed): a hit on anything
        // but a player forgotten while it runs, so it runs on to the players.
        uintptr_t hit = 0;
        if (run && mem::Read(body + 0x12B0, hit) && hit && hit != actors::Player(0) && hit != actors::Player(1)) {
            static uintptr_t told = 0;
            if (hit != told) {
                const char* name = UnitClassName(hit);
                LOG("ndesu driver: its charge's run hit %08X (%s): forgotten, it runs on", static_cast<unsigned>(hit), name ? name : "?");
                told = hit;
            }
            mem::Write<uintptr_t>(body + 0x12B0, 0);
        }
    }
    if (g_tackleSwapBody.load(std::memory_order_relaxed) == body && !g_tackleSeen && action != kTackle && now - g_tackleSwapAt > 2000) {
        g_tackleSwapBody = 0;
        LOG("ndesu driver: its charge never started (action %X)", action);
    }
    if (action == kPoleAtk) {  // its horizontal swing as RE4's tree backhand: at the RE4 attacks' speed
        uint16_t layerMotion = 0;
        const uint32_t ours = g_poleSwapMotion.load(std::memory_order_relaxed);
        if (ours && mem::Read(body + 0x380 + 4, layerMotion) && layerMotion == (ours & 0xFFFF))
            mem::Write<float>(body + 0x380 + 0x24, g_re4AttackSpeed.load(std::memory_order_relaxed));
    }
    if (action == kPoleAtkDown && g.pole && HoldsPole(body)) {  // its downward swing's impact: its pole broken there (BreakPole)
        float frame = 0.0f;
        uint16_t motion = 0;
        mem::Read(body + 0x380 + 0x18, frame);
        mem::Read(body + 0x380 + 4, motion);
        if (frame >= kPoleImpactFrame) {
            const bool broken = BreakPole(body);
            LOG("ndesu driver: its downward swing's impact (motion %X frame %.0f): its pole %s", motion, frame,
                broken ? "broken on the ground" : "not broken");
        }
    }
    if (action == kPillar && previous != kPillar) g.pillarAt = now;
    if (previous == kPillar && action != kPillar) {
        g.pole = HoldsPole(body);
        g.poleBlows = 0;
        LOG("ndesu driver: its Pillar over after %.1f s: %s", (now - g.pillarAt) / 1000.0f, g.pole ? "its pole in hand" : "cut, no pole");
    }
    if (!g.pole && action != kPillar && HoldsPole(body)) {  // held already (a trainer reload while it held it)
        g.pole = true;
        g.poleBlows = 0;
        LOG("ndesu driver: its pole in hand (held already)");
    }
    if (g.pole && action != kPillar && !HoldsPole(body)) {
        g.pole = false;
        LOG("ndesu driver: its pole let go of after %d blows (action %X): its other attacks again", g.poleBlows, action);
    }
    // Its steering point on that player (also written now: its other readers, VA 0x8E0B5C / 0x8D4BF6, see it too); a Gigante move striking:
    // held straight ahead from the strike's launch (GigaStriking), on the player again between its blows.
    const float* point = g.chargeLocked ? g.chargePoint : to;
    if (g_giga.playing >= 0 && g_giga.body == body) {
        const bool striking = GigaStriking(g_giga.playing, g_giga.frame, now - g_giga.startedAt);
        if (striking && !g_giga.aimHeld) {
            const float yaw = facing / 57.29578f;
            g_giga.aimPoint[0] = at[0] + std::sin(yaw) * 5000.0f;
            g_giga.aimPoint[1] = at[1];
            g_giga.aimPoint[2] = at[2] + std::cos(yaw) * 5000.0f;
        }
        g_giga.aimHeld = striking;
        if (striking) point = g_giga.aimPoint;
    } else {
        g_giga.aimHeld = false;
    }
    std::memcpy(g_steerAt, point, sizeof(g_steerAt));
    if (EnsureSteerHook()) {
        g_steerBody = body;
        mem::SafeWrite(reinterpret_cast<void*>(body + 0x1B80), point, 3 * sizeof(float));
    }

    // Its own attacks at the truck (user, 2026-11-21: "it turned to us, then back to the truck, and charged the truck, which destroyed
    // it and killed us"): an attack it began by itself (not this driver's within 2.5 s) is cut unless a player stands in front within
    // reach - for its Tackle (the charge), a player in front at any distance.
    const bool attacking = action >= 0xB && action <= 0x16;
    const bool ownAttack = attacking && (action != g.asked || now - g.askedAt > 2500);
    if (ownAttack && action != previous) {
        // Never its Quakes F-11 on foot (user, 2026-11-21: "it struck the ground, a QTE to hold on appeared, Chris was thrown off the
        // map, stuck in the void": they shake the truck, their reaction is the riders'). Its pole attacks, pickups and pillar (12-16)
        // always left to it (user: "do not cut the others").
        const bool quake = action >= 0xF && action <= 0x11;
        const bool fair = !quake && action != kSwing && (action >= 0x12 ||
                                     (std::fabs(off) < 35.0f && (action == kTackle || best <= kAttackReach + 100.0f)));
        LOG("ndesu driver: its own action %X with player %d at %.1f m, %+.0f deg: %s", action, target + 1, best / 100.0f, off,
            fair ? "kept" : "cut");
        if (!fair) {
            g.nextAsk = 0;
            g.turning = -1;
            g.asked = 0xFFFFFFFF;
        } else {
            g.asked = action;  // kept: not cut later
            g.askedAt = now;
        }
    }
    // Its own turns back to the truck too: taken over at once (this driver asks its turns itself).
    const bool ownTurn = action >= kTurnFirst && action < kTurnFirst + kTurnCount && g.turning < 0 && action != g.asked;
    if (ownTurn && action != previous)
        LOG("ndesu driver: its own Turn %X with player %d at %.1f m, %+.0f deg: taken over", action, target + 1, best / 100.0f, off);
    const bool cutting = (ownAttack && action != g.asked) || ownTurn;
    // Only between its own actions: waiting or walking (never in its attacks, a turn, a damage, its parasite's phases), or an attack of
    // its own being cut.
    if ((action > kMoveLast && !cutting) || g.turning >= 0) return;

    // Small gaps closed smoothly (60 degrees a second) while it waits ("it struggles to find us"); while it walks, its own steering
    // toward the point above does it.
    if (!cutting && action == kWait && dt > 0.0f && std::fabs(off) <= 100.0f) {
        const float step = std::min(std::fabs(off), 60.0f * dt);
        TurnBy(body, off > 0.0f ? step : -step);
    }
    if (now < g.nextAsk) return;

    // A player at its side or behind within reach, the Gigante test on: one of its moves for that side (kGigaSides) instead of a turn, two
    // times in three (else the turn).
    if (g_gigaCycle.load(std::memory_order_relaxed) && best <= kAttackReach && std::fabs(off) > kGigaFront && now >= g.nextAttack && !g.pole &&
        g_giga.playing < 0 && g_giga.pending < 0) {
        int options[8], n = 0;
        for (const GigaSide& s : kGigaSides)
            if (off >= s.from && off <= s.to && GigaInRange(s.move, best) && n < 8) options[n++] = s.move;
        const ULONGLONG hash = GetTickCount64() * 2654435761ull;
        if (n > 0 && (hash >> 9) % 3 != 0) {
            const int k = options[(hash >> 17) % static_cast<ULONGLONG>(n)];
            ++g.attacks;
            g.nextAttack = now + 1500;
            g.nextAsk = now + 600;
            g_gigaShown = ((g_gigaShown.load() >> 8) + 1) << 8 | k;
            const bool ok = PlayGiga(body, k, now);
            LOG("ndesu driver: player %d at %.1f m, %+.0f deg off its facing (%s) -> the Gigante's %s: %s", target + 1, best / 100.0f, off,
                std::fabs(off) >= 120.0f ? "behind it" : off > 0.0f ? "at its left" : "at its right", kGiga[k].name, ok ? "asked" : "refused");
            if (ok) return;
        }
    }
    // A Turn while it waits, or for a player well behind it (its own steering turns it while it walks).
    if (std::fabs(off) > kTurnFrom && (action == kWait || cutting || std::fabs(off) > 120.0f)) {
        int pick = -1;
        float left = std::fabs(off);
        for (int k = 0; k < static_cast<int>(kTurnCount); ++k) {
            const float rest = std::fabs(Wrap(off - g.turns[k]));
            if (rest < left) {
                left = rest;
                pick = k;
            }
        }
        if (pick >= 0) {
            g.turning = pick;
            g.turnStart = facing;
            g.turnBegun = false;
            g.nextAsk = now + 400;
            Ask(body, kTurnFirst + static_cast<uint32_t>(pick), "turn to the player", target, best, off);
            return;
        }
    }
    // Its pole in hand: its own swings from 8.5 m (its PoleAtk 12, its downward 13 one time in three), until the game makes it let go of it.
    if (g.pole && best <= kPoleReach && std::fabs(off) < 35.0f && now >= g.nextAttack) {
        g.nextAttack = now + 1500;
        g.nextAsk = now + 600;
        const int roll = static_cast<int>(GetTickCount64() * 2654435761ull >> 13) % 3;
        const uint32_t swing = roll == 0 ? kPoleAtkDown : kPoleAtk;
        ++g.poleBlows;
        if (swing == kPoleAtk && g_gigaCycle.load(std::memory_order_relaxed) && EnsureSetMotionHook()) {  // RE4's tree backhand instead
            const uint32_t ours = GiganteMotion(body, kGiga[kGigaPoleBackhand].slot);
            if (ours) {
                g_poleSwapMotion = ours;
                g_poleSwapAt = GetTickCount64();
                g_poleSwapBody = body;
            }
        }
        Ask(body, swing, swing == kPoleAtkDown ? "its pole, downward" : "its pole's swing", target, best, off);
        return;
    }
    if (best <= kAttackReach && !g.pole) {
        if (now < g.nextAttack) {
            if (cutting) Ask(body, kWait, "its own attack cut: wait", target, best, off);
            return;
        }
        ++g.attacks;
        g.nextAttack = now + 1500;
        g.nextAsk = now + 600;
        // Test (Diagnostic): the Gigante's moves in turn, each as its swing C, its name on screen.
        if (g_gigaCycle.load(std::memory_order_relaxed) && EnsureSetMotionHook()) {
            int k = kCycleMoves[g_gigaNext++ % kGigaCycleCount];
            for (int tries = 0; tries < kGigaCycleCount && (!GigaInRange(k, best) || !GigaSideOk(k, off)); ++tries)
                k = kCycleMoves[g_gigaNext++ % kGigaCycleCount];
            const uint32_t motion = GigaInRange(k, best) && GigaSideOk(k, off) ? GiganteMotion(body, kGiga[k].slot) : 0;
            if (motion) {
                g_giga.body = body;
                g_giga.motion = motion;
                g_giga.pending = k;
                g_giga.askedAt = now;
                g_giga.sawOurs = false;
                g_giga.asking = true;
                const bool ok = Request(body, CarrierOf(k));
                g_giga.asking = false;
                g.asked = CarrierOf(k);
                g.askedAt = now;
                if (!ok) g_giga.pending = -1;
                g_gigaShown = ((g_gigaShown.load() >> 8) + 1) << 8 | k;
                LOG("ndesu driver: player %d at %.1f m, %+.0f deg off its facing -> the Gigante's %s (its slam D, motion %X): %s", target + 1,
                    best / 100.0f, off, kGiga[k].name, motion, ok ? "asked" : "refused");
                return;
            }
        }
        if (g_cycleOn.load(std::memory_order_relaxed)) {
            const uint32_t attack = kCycle[(g.attacks - 1) % (sizeof(kCycle) / sizeof(kCycle[0]))];
            g_cycleAsked = ((g_cycleAsked.load() >> 8) + 1) << 8 | static_cast<int>(attack);
            Ask(body, attack, "attack cycle (test)", target, best, off);
            return;
        }
        const int roll = static_cast<int>(GetTickCount64() * 2654435761ull >> 7) % 100;
        if (roll < kKickWeight) Ask(body, kKick, "kick", target, best, off);
        else if (roll < kKickWeight + kSwingWeight) Ask(body, kSwing, "arm swing", target, best, off);
        else Ask(body, kSlam, "slam", target, best, off);
        return;
    }
    // From afar (kFar): a player in front farther than its reach, at most every 8 s, one chance in two (else it walks on, 4 s later again);
    // the Gigante's moves with its test on, its errands always (not with its pole in hand).
    if (best > kAttackReach && std::fabs(off) < 30.0f && now >= g.nextFar && g_giga.playing < 0 && g_giga.pending < 0) {
        const bool giga = g_gigaCycle.load(std::memory_order_relaxed);
        int total = 0, weights[kFarCount] = {};
        for (int i = 0; i < kFarCount; ++i) {
            const FarMove& f = kFar[i];
            if ((f.giga >= 0 && !giga) || g.pole || best < f.nearest || best > f.farthest) continue;
            if (f.native == kPoleMove && !FindPole(body)) continue;  // no pole left for it
            weights[i] = i == g.lastFar ? std::max(1, f.weight / 2) : f.weight;
            total += weights[i];
        }
        const int roll = static_cast<int>(GetTickCount64() * 2654435761ull >> 11) % 100;
        if (total > 0 && roll < 50) {
            int pick = static_cast<int>((GetTickCount64() * 2246822519ull >> 15) % static_cast<ULONGLONG>(total)), k = 0;
            while (k < kFarCount - 1 && pick >= weights[k]) pick -= weights[k++];
            g.lastFar = k;
            g.nextFar = now + 8000;
            g.nextAsk = now + 1000;
            const FarMove& f = kFar[k];
            if (f.giga == kGigaCharge && AskGiganteCharge(body, now, target, best, off)) return;  // in its own Tackle
            if (f.giga >= 0) {
                g_gigaShown = ((g_gigaShown.load() >> 8) + 1) << 8 | f.giga;
                const bool ok = PlayGiga(body, f.giga, now);
                LOG("ndesu driver: player %d at %.1f m, %+.0f deg off its facing -> from afar, the Gigante's %s: %s", target + 1, best / 100.0f,
                    off, kGiga[f.giga].name, ok ? "asked" : "refused");
                if (ok) return;
            } else {
                if (f.native == kPoleMove) {  // walked there by this driver (FindPole)
                    g.poleWalk = FindPole(body);
                    g.poleWalkUntil = now + 15000;
                    LOG("ndesu driver: player %d at %.1f m -> from afar, walked to its pole %08X", target + 1, best / 100.0f,
                        static_cast<unsigned>(g.poleWalk));
                    if (g.poleWalk) return;
                }
                Ask(body, f.native, f.native == kRockMove ? "from afar, a rock's errand" : "from afar, a pole's errand", target, best, off);
                return;
            }
        } else {
            g.nextFar = now + 4000;
        }
    }
    // Its charge (user, 2026-11-22: "it should also walk to me: staying far away I keep it in a loop of charges, too easy"): at most one
    // every 15 s, and only one chance in two when it may (else it walks on and may try again 4 s later).
    if (best >= kTackleFrom && std::fabs(off) < 20.0f && now >= g.nextTackle && !g.pole) {
        const int roll = static_cast<int>(GetTickCount64() * 2654435761ull >> 9) % 100;
        if (roll < 50) {
            g.nextTackle = now + 15000;
            g.nextAsk = now + 1000;
            // The Gigante test: its chf0 charge (user, 2026-11-22: "faster, it will replace the native").
            if (g_gigaCycle.load(std::memory_order_relaxed) && AskGiganteCharge(body, now, target, best, off)) return;
            Ask(body, kTackle, "tackle", target, best, off);
            return;
        }
        g.nextTackle = now + 4000;
        LOG("ndesu driver: player %d at %.1f m: no charge this time, it walks", target + 1, best / 100.0f);
    }
    if (action != kMoveForward || cutting) {
        g.nextAsk = now + 600;
        Ask(body, kMoveForward, "walk to the player", target, best, off);
    }
}
// inventory.cpp's NdesuOnFootTick (game thread, every frame): its kneels' cutscenes (user, 2026-11-22: "remove the first cutscene too,
// but only on foot"; "the others can go, even on the truck"): skipped while it is fought on foot, and on the truck once its first kneel is
// over (its PlagaWait 1A / 1B left) in this fight (its body: a checkpoint's fight is a new one). Outside its arena: the game's.
void NdesuKneelWatch(bool inArena, bool onFoot) {
    static uintptr_t body = 0;
    static bool seenDown = false;
    static ULONGLONG findAt = 0;
    if (!inArena || !actors::InGame()) {
        body = 0;
        seenDown = false;
        g_firstKneelDone = false;
        g_kneelSkip = false;
        g_kneelBody = 0;
        KneelCameras(false);
        return;
    }
    const ULONGLONG now = GetTickCount64();
    if (now >= findAt) {
        findAt = now + 1000;
        const uintptr_t found = FindBody();
        if (found != body) {
            body = found;
            seenDown = false;
            g_firstKneelDone = false;
            g_kneelCutscenes = 0;
            if (body) EnsureKneelCutsceneHook();
        }
    }
    uint32_t action = 0;
    if (body && mem::Read(body + 0x10E0, action)) {
        const bool down = action == 0x1A || action == 0x1B;
        if (down) {
            seenDown = true;
        } else if (seenDown && !g_firstKneelDone) {
            g_firstKneelDone = true;
            LOG("ndesu driver: its first kneel over: the next ones without their cutscenes (on the truck too)");
        }
    }
    const bool skip = body && (onFoot || g_firstKneelDone);
    g_kneelSkip = skip;
    g_kneelBody = body;
    g_kneelOnFoot = onFoot;
    KneelCameras(skip);
}

// swaps.cpp's actor SetMotion hook (game thread): the Ndesu's slam asked for a Gigante move plays ours on layer 0; its own later motions
// are dropped while ours plays (0xFFFFFFFF: the request not made).
uint32_t NdesuGiganteMotion(uintptr_t self, uint32_t layer, uint32_t motion) {
    // The remake's charge in its own Tackle (AskGiganteCharge): each of its motions given the remake's.
    if (layer == 0 && self && self == g_tackleSwapBody.load(std::memory_order_relaxed)) {
        uint32_t action = 0;
        mem::Read(self + 0x10E0, action);
        if (action == kTackle) {
            g_tackleSeen = true;
            const uint32_t own = motion & 0xFFFF;
            const uint32_t ours = own == 0x42 ? g_tackleOurs[0] : (own == 0x32 || own == 0x33) ? g_tackleOurs[1] : own == 0x34 ? g_tackleOurs[2] : 0;
            if (ours) {
                LOG("ndesu driver: its charge's motion %X -> the remake's %X", own, ours);
                return ours;
            }
        } else if (g_tackleSeen) {
            g_tackleSwapBody = 0;
            g_tackleSeen = false;
            LOG("ndesu driver: its charge over (now action %X)", action);
        }
    }
    // The climb on its plaga (ClimbTick): its side of the pair kept, its own requests there not made.
    if (layer == 0 && self && self == g_climbBody.load(std::memory_order_relaxed)) {
        const uint32_t ours = g_climbMotion.load(std::memory_order_relaxed);
        if (ours && (motion & 0xFFFF) != (ours & 0xFFFF)) return 0xFFFFFFFFu;
    }
    // After the catch on its back (ClimbThrow): it stands already, its own getup from the kneel (its PlagaWait's last phase) is RE4's stand.
    if (layer == 0 && self && self == g_riseBody.load(std::memory_order_relaxed)) {
        uint32_t action = 0;
        mem::Read(self + 0x10E0, action);
        const uint32_t rise = g_riseMotion.load(std::memory_order_relaxed);
        if (GetTickCount64() - g_riseArmedAt.load(std::memory_order_relaxed) > 3000) {
            g_riseBody = 0;
            LOG("ndesu climb: its getup never came (action %X)", action);
        } else if (rise && (action == 0x1A || action == 0x1B)) {
            g_riseBody = 0;
            LOG("ndesu climb: its getup's motion %X -> RE4's stand after the throw %X", motion, rise);
            return rise;
        }
    }
    // Its pole's horizontal swing (PoleAtk 12) as RE4's tree backhand (user, 2026-11-22: "the tree's horizontal backhand, to replace the
    // Ndesu's pole attacks that hit too high"): armed by the driver when it asks it (the Gigante's moves on).
    if (layer == 0 && self && self == g_poleSwapBody.load(std::memory_order_relaxed)) {
        uint32_t action = 0;
        mem::Read(self + 0x10E0, action);
        const uint32_t ours = g_poleSwapMotion.load(std::memory_order_relaxed);
        if (action == kPoleAtk && ours) {
            g_poleSwapBody = 0;
            LOG("ndesu driver: its pole's swing %X -> RE4's tree backhand %X", motion, ours);
            return ours;
        }
        if (GetTickCount64() - g_poleSwapAt.load(std::memory_order_relaxed) > 1500) g_poleSwapBody = 0;
    }
    Giga& s = g_giga;
    if (layer != 0 || !self || self != s.body || (s.pending < 0 && s.playing < 0)) return motion;
    uint32_t action = 0;
    mem::Read(self + 0x10E0, action);
    if (s.pending >= 0 && (action == CarrierOf(s.pending) || s.asking)) {
        s.playing = s.pending;
        s.pending = -1;
        s.startedAt = DriverNow();
        s.blow = -1;
        s.headArmed = false;
        Place(self, s.from);
        Facing(self, s.facing);
        {
            float p1At[3]{};
            const uintptr_t p1 = actors::Player(0);
            s.startDistance = p1 && Place(p1, p1At) ? std::hypot(p1At[0] - s.from[0], p1At[2] - s.from[2]) : 0.0f;
        }
        WidenHands(self, true);
        if (RightKick(s.playing)) KickOnRightLeg(self, true);
        LOG("ndesu gigante: %s starts (its action %X, its motion %X -> ours %X)", kGiga[s.playing].name, action, motion, s.motion);
        return s.motion;
    }
    if (s.playing >= 0 && action == CarrierOf(s.playing)) return 0xFFFFFFFFu;
    return motion;
}

// The render thread: the grab's presses, the attack key, a usable knife (see g_grabInputWanted); once per frame whichever option ticks.
// The game's button k (kClimbKeys: action, partner action, run) as player 1 holds it (user, 2026-11-24: "on the pad, pressing X does not put
// me back on the turret though the prompt shows X"): a pad's buttons never go through the button queries, and the prompts' X is not in the
// player's movement mask either (logged 12:15: only the sticks' 0x10000..0x800000 and the run's 0x4000 there) - the pad's physical button
// then (hotkeys.cpp's XInput read, as the shortcuts): X the action, B the partner action, A the run; "Toutes les actions sur A" trades A
// and X for the game (quick_knife.cpp SwapPadAX). Else the game's button query.
bool ClimbButtonHeld(int k) {
    if (k < 0 || k > 2) return false;
    if (Player1PadInUse()) {
        constexpr uint16_t kA = hotkeys::kPadFirst + 12, kB = hotkeys::kPadFirst + 13, kX = hotkeys::kPadFirst + 14;
        const bool onA = AllActionsOnA();
        return hotkeys::Held(k == 0 ? (onA ? kA : kX) : k == 1 ? kB : (onA ? kX : kA));
    }
    return RawButtonHeld(static_cast<int>(kClimbKeys[k]), -1) || RawButtonHeld(static_cast<int>(kClimbKeys[k]), Player1Pad());
}
bool ActionButtonHeld() { return ClimbButtonHeld(0); }
// Player 2's action button (a person here): its pad's physical button while player 1 plays the keyboard (hotkeys.cpp reads one pad: the
// other player's then, read through AllDevices), else its own keys through the game's query with its pad index.
bool Player2ActionHeld() {
    const uintptr_t p2 = actors::InGame() && Player2Local() ? actors::Player(1) : 0;
    uint8_t pad = 0;
    if (!p2 || !mem::Read(p2 + 0x2D9C, pad) || pad > 3) return false;
    if (Player2PadInUse()) {
        if (Player1PadInUse()) return false;  // two pads: which XInput user is its own is not known yet
        const hotkeys::AllDevices every;
        return hotkeys::Held(static_cast<uint16_t>(hotkeys::kPadFirst + (AllActionsOnA() ? 12 : 14)));
    }
    return RawButtonHeld(kActionButton, pad);
}

void GrabInputTick() {
    static ULONGLONG last = 0;
    static bool wasWanted = false;
    const ULONGLONG now = GetTickCount64();
    if (now == last) return;
    g_timeFactor.store(GrabTimeFactor(), std::memory_order_relaxed);  // the driver's clock (DriverNow)
    // The camera raised to him while held, eased (a fifth of the way each 40 ms or so), given back once down.
    {
        static float raised = 0.0f;
        const float dt = last ? std::min(0.1f, (now - last) / 1000.0f) : 0.0f;
        const float want = g_grabCameraRaise.load(std::memory_order_relaxed);
        if (want > 0.0f || raised > 0.0f) {
            raised += (want - raised) * std::min(1.0f, dt * 5.0f);
            if (want <= 0.0f && raised < 5.0f) raised = 0.0f;
            SetCameraRaise(raised);
        }
    }
    last = now;
    // Back on the turret: the action button pressed by the truck.
    {
        static bool previous = false;
        const bool held = ActionButtonHeld();
        if (held && !previous && NearTruckToRemount() && GrabTimeFactor() > 0.0f) {
            LOG("ndesu on foot: back on the turret asked (%.0f cm from his place by the truck)", ArenaRemountDistance());
            AskNdesuRemount();
        }
        previous = held;
        // Player 2 played by a person here: its own press by its own place (both back on all the same).
        static bool previous2 = false;
        const bool held2 = NearTruckToRemountOf(1) && Player2ActionHeld();
        if (held2 && !previous2 && GrabTimeFactor() > 0.0f) {
            LOG("ndesu on foot: back on the turret asked by player 2 (%.0f cm from its place by the truck)", ArenaRemountDistanceOf(1));
            AskNdesuRemount();
        }
        previous2 = held2;
    }
    if (g_ndesuKnifeWearDue.exchange(false))
        KnifeWearUnits(0, g_ndesuKnifeWear.load(std::memory_order_relaxed), "the Ndesu's knife escape");
    const bool attack = GrabAttackPressed();  // once a frame (its press edge)
    // The climb on the kneeling Ndesu (ClimbTick): a usable knife, the action press by it, the attack presses on its back, the knife's wear.
    {
        g_climbKnife = GrabKnifeUsable();
        static bool previous = false;
        const bool held = ActionButtonHeld();
        if (held && !previous && g_climbOffer.load(std::memory_order_relaxed) && GrabTimeFactor() > 0.0f) g_climbAsk.fetch_add(1);
        previous = held;
        // On its back: the QTE's button mashed (its rate over the last second), another of the three first = the wrong one.
        static bool keysWere[3] = {};
        static ULONGLONG presses[32] = {};
        static int pressCount = 0;
        static bool anyPress = false;
        const int key = g_climbKey.load(std::memory_order_relaxed);
        const bool pad = Player1PadInUse();
        for (int k = 0; k < 3; ++k) {
            const bool down = ClimbButtonHeld(k);
            const bool edge = down && !keysWere[k];
            keysWere[k] = down;
            if (!edge || key < 0 || !g_climbOnBack.load(std::memory_order_relaxed) || GrabTimeFactor() <= 0.0f) continue;
            if (k == key) {
                presses[pressCount++ % 32] = now;
                anyPress = true;
                g_climbMashes.fetch_add(1);
                g_climbLastMash = DriverNow();
            } else if (!anyPress && !g_climbActionOnly.load(std::memory_order_relaxed) &&
                       now - g_climbOnBackAt.load(std::memory_order_relaxed) >= kClimbWrongGraceMs) {
                LOG("ndesu climb: button %X pressed first, the QTE's is %X (%s)", kClimbKeys[k], kClimbKeys[key], pad ? "pad" : "keyboard");
                g_climbWrong = true;
            }
        }
        if (key < 0) anyPress = false;
        int recent = 0;
        for (int i = 0; i < 32; ++i) recent += presses[i] && now - presses[i] <= 1000;
        g_climbRate.store(static_cast<float>(recent), std::memory_order_relaxed);
        if (g_climbWearDue.exchange(false)) KnifeWearUnits(0, g_climbWear.load(std::memory_order_relaxed), "the climb on the Ndesu");
    }
    const bool wanted = g_grabInputWanted.load(std::memory_order_relaxed);
    if (!wanted) {
        wasWanted = false;
        GrabStrugglePresses();  // its state kept current (the pad stick's side)
        return;
    }
    if (!wasWanted) LogGrabKnife("at the catch");
    wasWanted = true;
    g_grabPressCount.fetch_add(GrabStrugglePresses());
    const bool usable = g_ndesuKnifeOn.load(std::memory_order_relaxed) && GrabKnifeUsable();
    g_grabKnifeUsable = usable;
    if (attack) {
        g_grabKnifePress.fetch_add(1);
        if (!usable) LogGrabKnife("the attack key pressed, no knife");
    }
}

// player.cpp's contact hook: the Ndesu holding player 1, 0 if none.
uintptr_t NdesuGrabHolder() { return g_grabHolder.load(std::memory_order_relaxed); }

namespace {
// "Combat du Ndesu à pied : luminosité" (user, 2026-11-22: "raise the brightness in this fight: there are corners where nothing can be
// seen", "an option checked by default"). Each viewport's uColorCorrectFilter ([[RVA 0xDB2384] + 0x74 / + 0x78], vtable RVA 0xCAFF08;
// patch_features.cpp "Supprimer le filtre de couleur") gets the area's correction every frame from VA 0x7C2F80 (thiscall(filter, source),
// ret 4), its colour matrix at +0x330 (4x4, row-major). Right after that copy, while it is fought on foot: the matrix's 3x3 colour block
// times the gain, a small lift on its offset row; from the value the game copied (or, the copy skipped by that option, the value before
// the first change) - never on top of its own last write; given back when it ends.
using ColorCopyFn = void(__fastcall*)(void* self, void* edx, void* source);
ColorCopyFn g_colorCopy = nullptr;
std::atomic<float> g_brightness{ 1.0f };  // 1 = off
struct Brighten {
    uintptr_t filter = 0;
    float base[16]{}, written[16]{};
    bool active = false;
};
Brighten g_brighten[2];
std::mutex g_brightenLock;

void BrightenFilters() {
    const float gain = g_brightness.load(std::memory_order_relaxed);
    const bool on = gain > 1.0f && g_powerBody.load(std::memory_order_relaxed) != 0;
    uintptr_t set = 0;
    if (!mem::Read(reinterpret_cast<uintptr_t>(mem::Rva(0xDB2384)), set) || !set) return;
    std::lock_guard lock(g_brightenLock);
    for (int v = 0; v < 2; ++v) {
        uintptr_t filter = 0, vtable = 0;
        if (!mem::Read(set + 0x74 + 4 * v, filter) || !filter || !mem::Read(filter, vtable) ||
            vtable != reinterpret_cast<uintptr_t>(mem::Rva(0xCAFF08)))
            continue;
        Brighten& b = g_brighten[v];
        if (b.filter != filter) b = Brighten{ .filter = filter };
        float m[16]{};
        if (!mem::SafeRead(reinterpret_cast<void*>(filter + 0x330), m, sizeof(m))) continue;
        const bool ours = b.active && std::memcmp(m, b.written, sizeof(m)) == 0;  // the copy did not run since our write
        if (!on) {
            if (ours) mem::SafeWrite(reinterpret_cast<void*>(filter + 0x330), b.base, sizeof(b.base));
            b.active = false;
            continue;
        }
        if (!ours) std::memcpy(b.base, m, sizeof(m));  // a fresh copy of the game's (or the first time)
        float out[16];
        std::memcpy(out, b.base, sizeof(out));
        for (int r = 0; r < 3; ++r)
            for (int c = 0; c < 3; ++c) out[r * 4 + c] = b.base[r * 4 + c] * gain;
        const float lift = (gain - 1.0f) * 0.04f;
        for (int c = 0; c < 3; ++c) out[12 + c] = b.base[12 + c] + lift;
        mem::SafeWrite(reinterpret_cast<void*>(filter + 0x330), out, sizeof(out));
        std::memcpy(b.written, out, sizeof(out));
        b.active = true;
    }
}

void __fastcall HookColorCopy(void* self, void* edx, void* source) {
    g_colorCopy(self, edx, source);
    BrightenFilters();
}

// The truck's prompt (user, 2026-11-22: "a prompt on the truck saying press <the trainer's key> to get off the truck"): on a turret of the
// truck (its arena and the chase), the shortcut(s) of "Descente de la tourelle" (none bound: no prompt), drawn as the trainer's
// other prompts (licker.cpp's knife prompt).
// A game button's key name: the keyboard's binding (config [RVA 0xDB2158], set [+0x20], button b's code at config + set * 0x8C74 + 0xA8 +
// 4b; codes 1..0x61 keys, VK [RVA 0xCE5EF0 + 4 code], 0x62.. mouse - MODLOG), on a pad the button's name.
// On a pad its letter (user, 2026-11-24: "on the pad: A if the actions on A is checked, X if not; the mash prompts X, A or B"): the game's
// action (mask 0x8000) is the pad's X, its run (0x4000) A, its partner action (0x2000) B (quick_knife.cpp's icon table); "Toutes les actions
// sur A" trades A and X for the game.
std::string ClimbKeyName(int k, int who = 0) {
    static const char* const kNames[3] = { N_("Action"), N_("Action partenaire"), N_("Course") };
    if (k < 0 || k > 2) return "?";
    if (who == 0 ? Player1PadInUse() : Player2PadInUse()) {  // the pad in use
        const bool onA = AllActionsOnA();
        return k == 0 ? (onA ? "[A]" : "[X]") : k == 1 ? "[B]" : (onA ? "[X]" : "[A]");
    }
    uintptr_t config = 0;
    uint32_t set = 0, code = 0, vk = 0;
    if (mem::Read(reinterpret_cast<uintptr_t>(mem::Rva(0xDB2158)), config) && config && mem::Read(config + 0x20, set) && set < 8 &&
        mem::Read(config + set * 0x8C74 + 0xA8 + 4 * kClimbKeys[k], code) && code >= 1 && code <= 0x61 &&
        mem::Read(reinterpret_cast<uintptr_t>(mem::Rva(0xCE5EF0)) + 4 * code, vk) && vk > 0 && vk < 256)
        return "[" + hotkeys::KeyName(static_cast<uint16_t>(vk)) + "]";
    return i18n::Tr(kNames[k]);
}

// One player's prompt text ("" none). In the local co-op split screen each player gets its own in its part (user, 2026-11-24: "the partner
// never gets the prompts"), its get-off shortcut as bound on its own device (features.cpp sends each device's shortcuts to its player); the
// climb on the Ndesu stays player 1's.
std::string TruckPromptText(int who, bool split) {
    static Feature* const getOff = Find("vehicle.ndesu_on_foot");
    if (!getOff) return {};
    if (OnArenaTurretOf(who)) {
        const bool pad = who == 0 ? Player1PadInUse() : Player2PadInUse();
        std::string keys;
        for (const hotkeys::Binding* b : { &getOff->hotkey, &getOff->hotkey2 }) {
            if (!b->IsBound() || (split && (b->key >= hotkeys::kPadFirst) != pad)) continue;
            keys += (keys.empty() ? "" : i18n::Tr(" ou ")) + hotkeys::ToString(*b);
        }
        if (keys.empty()) return {};
        return i18n::Tr("Appuyez sur ") + keys + i18n::Tr(" pour descendre du camion");
    }
    // The action button's key on the keyboard (user, 2026-11-24: "it says press action instead of E"), its letter on a pad.
    if (NearTruckToRemountOf(who)) return ClimbKeyName(0, who) + i18n::Tr(" : remonter sur la tourelle");
    if (who != 0) return {};
    if (g_climbOffer.load(std::memory_order_relaxed))
        return g_climbKnife.load(std::memory_order_relaxed) ? ClimbKeyName(0) + i18n::Tr(" : monter sur le Ndesu")
                                                            : i18n::Tr("Il faut un couteau pour monter sur le Ndesu");
    if (g_climbOnBack.load(std::memory_order_relaxed) && g_climbKey.load(std::memory_order_relaxed) >= 0)
        return i18n::Tr("Martelez ") + ClimbKeyName(g_climbKey.load(std::memory_order_relaxed)) + i18n::Tr(" pour poignarder le parasite !");
    return {};
}

// Drawn once a player by the dispatcher (features.cpp OnHudPerPlayer: PromptPlayer(), moved into its part of the split screen).
void DrawTruckPrompt() {
    if (!game::IsSupported()) return;
    const std::string text = TruckPromptText(PromptPlayer(), Player2Local());
    if (text.empty()) return;
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    const ImVec2 screen = ImGui::GetIO().DisplaySize;
    const ImVec2 size = ImGui::CalcTextSize(text.c_str());
    const float width = size.x + 40.0f;
    const ImVec2 box(screen.x * 0.5f - width * 0.5f, screen.y * 0.84f);
    dl->AddRectFilled(box, ImVec2(box.x + width, box.y + size.y + 20.0f), IM_COL32(15, 10, 10, 190), 6.0f);
    dl->AddRect(box, ImVec2(box.x + width, box.y + size.y + 20.0f), IM_COL32(230, 200, 120, 255), 6.0f, 0, 2.0f);
    dl->AddText(ImVec2(box.x + 20.0f, box.y + 10.0f), IM_COL32(255, 235, 190, 255), text.c_str());
}

bool EnsureColorCopyHook() {
    if (g_colorCopy) return true;
    uint8_t* const target = mem::Rva(0x3C2F80);
    static constexpr uint8_t kExpected[] = { 0x55, 0x8B, 0xEC, 0x83, 0xE4, 0xF0, 0x8B, 0x45, 0x08 };
    if (!mem::IsGameCode(target, sizeof(kExpected)) || std::memcmp(target, kExpected, sizeof(kExpected)) != 0) {
        LOG("ndesu brightness: unexpected bytes at the colour copy %s", mem::Hex(target, sizeof(kExpected)).c_str());
        return false;
    }
    void* original = nullptr;
    const MH_STATUS created = MH_CreateHook(target, reinterpret_cast<void*>(&HookColorCopy), &original);
    if ((created != MH_OK && created != MH_ERROR_ALREADY_CREATED) || MH_EnableHook(target) != MH_OK) return false;
    g_colorCopy = reinterpret_cast<ColorCopyFn>(original);
    LOG("ndesu brightness: colour copy hook installed at %p", target);
    return true;
}
}  // namespace

// "Combat du Ndesu à pied : puissance des armes" (user, 2026-11-22: "a multiplier of the weapons' power in this fight: the handgun 150,
// upgraded to 250, x1.5 with the trainer = 375; the slider takes that and multiplies it - the Ndesu is a bit tough"): the amounts its own
// virtual Damage gets (its body VA 0x8E19E0, its parasites VA 0x8E14F0: player.cpp's "Puissance des tourelles du camion" hooks; the
// Ndesu's health is its own float, not the enemies' SubHealth), i.e. after the weapon's power, its upgrades and the weapon table, times
// the slider; on foot only (the driver on).
int NdesuWeaponDamage(int amount) {
    const float power = g_ndesuPower.load(std::memory_order_relaxed);
    const uintptr_t body = g_powerBody.load(std::memory_order_relaxed);
    if (amount <= 0 || power == 1.0f || !body) return amount;
    // Only while it stands (user, 2026-11-22: "not on the parasite while the Ndesu kneels, else it dies in the first cycle; only while it
    // stands"): none from its fall to its knees (Damage 0x19) through its plaga's time (PlagaWait 0x1A / 0x1B, PlagaDie 0x1C).
    uint32_t action = 0;
    if (mem::Read(body + 0x10E0, action) && action >= 0x19 && action <= 0x1C) return amount;
    const float scaled = static_cast<float>(amount) * power;
    return scaled > 1e6f ? 1000000 : std::max(1, static_cast<int>(scaled));
}

void RegisterNdesuFoot(const char* category) {  // inventory.cpp's RegisterInventory (the option's category)
    OnRestore([] {
        KneelCameras(false);
        g_brightness = 1.0f;
        BrightenFilters();  // the colour matrix given back (the copy may be skipped by "Supprimer le filtre de couleur")
        for (wav::Sound& s : g_stabSounds) s.Close();  // their waveOut devices
        g_stabLoaded = -1;
    });
    OnHudPerPlayer(HudKind::Prompt, DrawTruckPrompt);
    static int shown = 0;
    Feature& bright = Add({ .id = "vehicle.ndesu_brightness", .name = "Combat du Ndesu à pied : luminosité",
                            .help = "Éclaircit l'image pendant le combat à pied contre le Ndesu (des coins de l'arène sont trop sombres) : x1 = "
                                    "l'image du jeu. Rendue normale à la fin du combat.",
                            .category = category, .kind = Kind::Toggle,
                            .available = [] { return game::IsSupported(); },
                            .value = 1.5f, .valueMin = 1.0f, .valueMax = 3.0f, .valueFormat = "x%.2f", .defaultOn = true });
    Feature* const bf = &bright;
    bright.set = [bf](bool on) {
        if (on && !EnsureColorCopyHook()) return false;
        g_brightness = on ? bf->value : 1.0f;
        if (!on) BrightenFilters();
        return true;
    };
    bright.tick = [bf] { g_brightness.store(bf->value, std::memory_order_relaxed); };
    static int gigaShown = 0;
    Add({ .id = "test.ndesu_gigante", .name = "Test : le Ndesu joue les attaques du Gigante (RE4 Remake) à tour de rôle",
          .help = "Recherche : à portée, le Ndesu joue une à une les attaques importées du Gigante de RE4 Remake (à la place de son slam) ; "
                  "le nom de chacune s'affiche à l'écran.",
          .category = "Diagnostic", .kind = Kind::Toggle,
          .set = [](bool on) {
              g_gigaCycle = on;
              return true;
          },
          .tick = [] {
              GrabInputTick();
              const int asked = g_gigaShown.load(std::memory_order_relaxed);
              if (asked == gigaShown) return;
              gigaShown = asked;
              Toast(std::string("Ndesu : ") + kGiga[(asked & 0xFF) % kGigaCount].name);
          },
          .available = [] { return game::IsSupported(); } });
    Feature& speed = Add({ .id = "vehicle.ndesu_speed", .name = "Combat du Ndesu à pied : vitesse du Ndesu",
                           .help = "Quand vous combattez le Ndesu à pied, ses mouvements et ses attaques vont plus vite (x1 = la vitesse du jeu).",
                           .category = category, .kind = Kind::Toggle,
                           .available = [] { return game::IsSupported(); },
                           .value = 1.2f, .valueMin = 1.0f, .valueMax = 2.0f, .valueFormat = "x%.2f", .defaultOn = true });
    Feature* const sf = &speed;
    speed.set = [sf](bool on) {
        g_speed = on ? sf->value : 0.0f;
        return true;
    };
    speed.tick = [sf] {
        g_speed.store(sf->value, std::memory_order_relaxed);
        GrabInputTick();
    };
    Feature& re4Speed = Add({ .id = "vehicle.ndesu_re4_speed", .name = "Combat du Ndesu : vitesse des attaques de RE4",
                              .help = "Les attaques du Gigante de RESIDENT EVIL 4 (2005) jouées par le Ndesu vont plus vite (en plus de leur "
                                      "x1,3 de base ; pas sa saisie ni sa prise sur son dos).",
                              .category = category, .kind = Kind::Toggle,
                              .available = [] { return game::IsSupported(); },
                              .value = 1.3f, .valueMin = 1.0f, .valueMax = 2.5f, .valueFormat = "x%.2f", .defaultOn = true });
    Feature* const rf = &re4Speed;
    re4Speed.set = [rf](bool on) {
        g_re4AttackSpeed = on ? rf->value : 1.0f;
        return true;
    };
    re4Speed.tick = [rf] { g_re4AttackSpeed.store(rf->value, std::memory_order_relaxed); };
    Feature& power = Add({ .id = "vehicle.ndesu_weapon_power", .name = "Combat du Ndesu à pied : puissance des armes",
                           .help = "Multiplie les dégâts que le Ndesu et ses parasites reçoivent quand vous le combattez à pied : la puissance de "
                                   "l'arme (avec ses améliorations et le tableau des armes du trainer) fois ce curseur.",
                           .category = category, .kind = Kind::Toggle,
                           .available = [] { return game::IsSupported(); },
                           .value = 1.5f, .valueMin = 1.0f, .valueMax = 5.0f, .valueFormat = "x%.2f", .defaultOn = true });
    Feature* const pf = &power;
    power.set = [pf](bool on) {
        if (on && !EnsureNdesuDamageHooks()) return false;
        g_ndesuPower = on ? pf->value : 1.0f;
        return true;
    };
    power.tick = [pf] { g_ndesuPower.store(pf->value, std::memory_order_relaxed); };
    Feature& knife = Add({ .id = "vehicle.ndesu_knife_escape", .name = "Combat du Ndesu : désaisie au couteau",
                           .help = "Quand le Ndesu (le Gigante) tient Chris dans sa main, un prompt « Attaque » le libère au couteau (le couteau en "
                                   "main ou dans la place surlignée de l'étui). Le curseur : les unités de durabilité retirées au couteau (avec "
                                   "« Durabilité du couteau » ; 0 = gratuit). Décochée : seulement se débattre.",
                           .category = category, .kind = Kind::Toggle,
                           .available = [] { return game::IsSupported(); },
                           .value = 20, .valueMin = 0, .valueMax = 1000, .valueFormat = "%.0f u. de durabilité", .defaultOn = true });
    Feature* const kf = &knife;
    knife.set = [](bool on) {
        g_ndesuKnifeOn = on;
        return true;
    };
    knife.tick = [kf] {
        g_ndesuKnifeWear.store(kf->value, std::memory_order_relaxed);
        GrabInputTick();
    };
    Feature& climb = Add({ .id = "vehicle.ndesu_climb", .name = "Combat du Ndesu : monter sur le Ndesu à genou",
                           .help = "Comme dans RE4 : quand le Ndesu est à genou (son parasite sorti), un prompt « Action » fait monter Chris sur "
                                   "son dos (un couteau en main ou dans la place surlignée de l'étui). Sur son dos, marteler la touche affichée "
                                   "(tirée au hasard : action, action partenaire ou course) poignarde le parasite, d'autant plus vite qu'on "
                                   "martèle (6 coups environ en martelant lentement, 15 au plus) ; au bout de 8 secondes, ou tout de suite si le "
                                   "couteau casse, il redescend. Une mauvaise touche d'abord : il est éjecté et perd de la vie. Le curseur : la "
                                   "part de la santé du parasite principal que 15 coups lui retirent (50 % : deux escalades rapides).",
                           .category = category, .kind = Kind::Toggle,
                           .available = [] { return game::IsSupported(); },
                           .value = 50, .valueMin = 5, .valueMax = 100, .valueFormat = "%.0f %% pour 15 coups", .defaultOn = true });
    Feature* const cf = &climb;
    climb.set = [](bool on) {
        g_climbOn = on;
        return true;
    };
    climb.tick = [cf] {
        g_climbShare.store(cf->value / 100.0f, std::memory_order_relaxed);
        GrabInputTick();
    };
    Feature& climbWear = Add({ .id = "vehicle.ndesu_climb_wear", .name = "Combat du Ndesu : usure du couteau par coup sur le parasite",
                               .help = "Les unités de durabilité qu'un coup de couteau sur le dos du Ndesu retire au couteau (avec « Durabilité du "
                                       "couteau » ; 0 = gratuit). Jusqu'à 15 coups par escalade.",
                               .category = category, .kind = Kind::Toggle,
                               .available = [] { return game::IsSupported(); },
                               .value = 5, .valueMin = 0, .valueMax = 200, .valueFormat = "%.0f u. de durabilité", .defaultOn = true });
    Feature* const cw = &climbWear;
    climbWear.set = [cw](bool on) {
        g_climbWear.store(on ? cw->value : 0.0f, std::memory_order_relaxed);
        return true;
    };
    climbWear.tick = [cw] { g_climbWear.store(cw->value, std::memory_order_relaxed); };
    Add({ .id = "vehicle.ndesu_climb_action_only", .name = "Combat du Ndesu : escalade, toujours la touche action",
          .help = "Sur le dos du Ndesu, la touche à marteler est toujours la touche action (plus de tirage au sort entre action, action "
                  "partenaire et course) : impossible de se tromper, il suffit de marteler vite.",
          .category = category, .kind = Kind::Toggle,
          .set = [](bool on) {
              g_climbActionOnly = on;
              return true;
          },
          .available = [] { return game::IsSupported(); } });
    Add({ .id = "test.ndesu_attack_cycle", .name = "Test : le Ndesu ne fait que son coup de pied (combat à pied)",
          .help = "Recherche : à la place du slam, le Ndesu joue son coup de pied (attaque B) ; chacun s'affiche à l'écran.",
          .category = "Diagnostic", .kind = Kind::Toggle,
          .set = [](bool on) {
              g_cycleOn = on;
              return true;
          },
          .tick = [] {
              const int asked = g_cycleAsked.load(std::memory_order_relaxed);
              if (asked == shown) return;
              shown = asked;
              char text[64];
              std::snprintf(text, sizeof(text), "Ndesu : attaque %X", asked & 0xFF);
              Toast(text);
          },
          .available = [] { return game::IsSupported(); } });
}
}  // namespace features
