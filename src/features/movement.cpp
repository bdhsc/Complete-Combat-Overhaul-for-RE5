// Move while aiming (user, 2026-10-15, like Nutelcio's "Enhanced Movement"): research prototype.
// The player plays its motions on 8 layers, records at unit + 0x380 + k*0xE0 (motions.log, layer dumps 2026-10-15):
// +0x04 motion (bank<<8|index), +0x0A mode, +0x0C blend frames, +0x14 weight, +0x18 frame, +0x1C length, +0x24
// speed, +0xD8 the per-joint slots (0x60 each, by joint index: +0x00 / +0x10 / +0x20 track pointers, +0x0C / +0x1C /
// +0x2C values; a joint without a track has them all 0, VA 0x59D690). Aim loop 0x1C: layer 0 stance 0x51A (weight
// ~0.9) + layers 1/2 turn variants 0x51B/0x519 (the rest of the weight), layers 3-5 the weapon's pitch poses (frame
// = pitch), 6 the hand, 7 (weight 1) the head / face. Walk 0x02 = layer 0 0x501 (+ 1/2 0x502/0x503), back 0x507.
// Actor SetMotion RVA 0x44CFF0 thiscall(layer, motion, float blend frames, float start frame, float speed, int mode).
// Skeleton: joints at [unit+0x318] (0x90 each: +5 parent index, +7 joint id), count [unit+0x314]; under the root
// (index 0) two branches: index 1 (upper body, ids 1...) and the joint id 0x0F (lower pelvis: both legs).
// Prototype: while player 1 aims (0x1C) or shoots (0x1E) and holds a direction button (0x00 forward, 0x01 back, 0x02
// left, 0x03 right), the walk plays on layer 7 with every joint but the lower-pelvis branch emptied (the aim keeps the
// upper body), and the player is moved along the aim yaw P+0x2A10 at the slider's speed; the game's collision still applies (user, 2026-10-20: no walking through walls or off
// ledges). Layer 7
// gets its own motion back when the direction is released or another action starts.
// Extended (user, 2026-10-20: Chris stopped during the aim start, and standing still to reload, switch weapons, heal,
// knife aim... is a pain): the player's actions are the cPlAction_pl_act_* classes in creation order, one less (DTI
// export: 0x1B weapon_ready_begin, 0x1C _loop, 0x1D _end, 0x1E weapon_fire, 0x1F weapon_reload, 0x20 weapon_change,
// 0x21 weapon_change_ready, 0x22 knife_ready_begin, 0x23 _loop, 0x24 _end, 0x25 / 0x26 knife from / to the weapon aim,
// 0x27 knife_attack; healing with an equipped herb: 0x5F then 0x60, recorded, health rises in 0x5F; 0x61 / 0x62 too). Their main motion is on layer 0; layer 7 only
// holds small ones (0x573 aim, 0x56E weapon change, 0x56F item use, 0x17E): the leg walk goes on it the same way.
// All of them strafe along Chris's yaw P+0x2A10 (equal to the unit quaternion +0x40 during actions, recorded). Moving
// relative to the camera and turning Chris toward the movement made him spin (user, 2026-10-20: the camera follows
// his yaw, so the goal turned with him); the user wants them like the aim.
#include "common/actors.hpp"
#include "common/features.hpp"
#include "common/game.hpp"
#include "common/hotkeys.hpp"
#include "common/log.hpp"
#include "common/mem.hpp"
#include "features/env_exec.hpp"
#include "hooks/hooks.hpp"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <deque>
#include <cmath>
#include <cstring>
#include <vector>

namespace features {
bool GameButtonHeld(int button, int pad);  // quick_knife.cpp
uint32_t Re9Motion(uint16_t index, bool quiet);  // re6_motions.cpp: re9_leon_moves.lmt on player 1 (RE9's close aim)
bool PlayerHeldByEnemy(uintptr_t p);              // camera.cpp: an enemy near him in a holding action (the struggle's end: the draw)
bool Player1AimHeld(bool knifeToo);        // below: the aim held, the pad's too (its held mask)
void AimWalkGameStep();                     // below: the aim walk's step, in player 1's update
void AimWalkGameStepP2();                   // below: player 2's (local co-op), in its update
void MaskLegLayerP2(uintptr_t p);           // below: player 2's leg layer masked to its legs
uint32_t WalkP2LayerMotion(uint32_t motion, uint32_t& start, uint32_t& speed, uint32_t& mode);  // below: its legs kept
void WalkPhaseStartP2(uint32_t layer, uint32_t motion, uint32_t& start);  // below
bool WalkP2Moving();                        // below
uint32_t Re4rCrouchMotionP2(uint16_t index); // re6_motions.cpp: player 2's walk diagonals
float WorldTimeSpeed();                     // time_speed.cpp
bool PlayerInventoryOpen(int index);        // pickup.cpp
int Player1Pad();  // movement.cpp: the pad index player 1's buttons are read with
bool RawButtonHeld(int button, int pad);   // quick_knife.cpp
void ForceRunHeld(bool on);                // quick_knife.cpp
void ForceRunHeldPad(int pad);             // quick_knife.cpp: player 2's own run on its device (-1 none)
void SetKeyboardPlayer2(bool keyboard);    // quick_knife.cpp: the keyboard is player 2's (its reads without a pad index)
void SetKeyboardPlayer2Runs(bool runs);     // quick_knife.cpp: its run toggle runs (those reads' run)
bool StaminaAllowsP2();                     // stamina.cpp: player 2's red arc not filling
void ForceDirectionForwardPad(int pad);    // quick_knife.cpp: player 2's direction buttons read as forward on its device (-1 none)
bool Player2Human();                       // player.cpp: a person plays player 2 (its controller byte not the AI's)
bool Player2Local();                       // player.cpp: a person plays player 2 on this computer (local co-op, not online)
void ForceDirectionForward(bool on);       // quick_knife.cpp: any direction button reads as forward
bool EnsurePlayerRequestHook();            // action_log.cpp: its quick turn refused in the RE6 locomotion
bool NormalCameraInMelee();                // camera.cpp: "Garder la caméra normale au corps à corps"
bool RocketCatchPlaying();                 // rocket_catch.cpp: player 1 in the rocket catch
bool RocketSlashPlaying();                 // rocket_catch.cpp: player 1 in the knife slash that sent a rocket back
bool EnsurePadQueryHooks();                // quick_knife.cpp
bool Player1Dying();                      // dying.cpp
bool StaminaAllows();                      // stamina.cpp: the red arc not filling
bool CameraRay(float* eye, float& yaw, float& pitch);
bool QuickShotHoldsPlayer();               // quick_knife.cpp: no move during the RE6-style quick shot
bool Re6OnGround();                        // wesker_moves.cpp: RE6's ground (lying, ducked, sliding under the aim)
uint32_t Re6EvadeMotion(uint16_t slot);    // wesker_moves.cpp: a motion of re6_evade.lmt in player 1's lists
int Player1CharacterIndex();               // swaps.cpp: 0 Chris, 1 Sheva, 2 Jill, 3 Wesker, 4 Josh, 5 Excella, 6 Barry, 7 Rebecca
bool PlayerInWeskerMove(uintptr_t p);      // wesker_moves.cpp: player 1 in a trainer move's carrier action
uint16_t PlayerHeldItem(uintptr_t player);  // knife.cpp
float Player1TimeSpeed();                  // time_speed.cpp: the game's time speed for player 1 (real-time moves follow it)
bool WeskerGuardPlaying();                 // wesker_moves.cpp: the parry's guard (carrier action 0x81)
bool PerfectParryPlaying();                // wesker_moves.cpp: the knife parry's riposte (Leon's perfect parry) or the knife repair (0x81)
float KnifeRepairProgress();               // wesker_moves.cpp: the knife repair's reload playing (>= 0)
// The knife repair's reload (the carrier 0x81) taken as a reload (user, 2026-11-16: "with the knife's reload Chris cannot turn with RE6's
// movement as with a weapon's reload, and the camera is locked"): turned by the mouse / stick, the camera free.
float PerfectParryProgress();             // wesker_moves.cpp: Leon's perfect parry playing (>= 0)
// The knife repair's reload, and Leon's perfect parry from 15 % (user, 2026-11-17: "RE6's moves accepted from 15 %"): taken as a reload
// by the RE6 locomotion (turned with the camera, the walk during actions).
bool RepairReload(uint32_t action) { return action == 0x81 && (KnifeRepairProgress() >= 0.0f || PerfectParryProgress() >= 0.15f); }
void Re6SprintChanged(uintptr_t p);        // re6_motions.cpp: the sprint started / stopped during the run
void QuickShotPadMask(uint32_t& held);     // quick_knife.cpp: the quick shots' aim / fire and the fire key on a pad
float WeskerGuardLegSpeed();               // wesker_moves.cpp: the leg layer's speed during the guard (1 / its factor)
bool Player1InventoryOpen();               // pickup.cpp: the real-time inventory open
void PadMouseWayStep(uintptr_t object);    // below: the pad's aim through the game's mouse aim (mask builder)
bool PadMouseWayNow();                     // below: on this frame (the left stick is hidden from the game then)
bool PadMouseWayWanted();                  // below
bool EnsureSetMotionHook();                // swaps.cpp: LowReadyLayerMotion asked there
bool CrouchWalking();                       // wesker_moves.cpp: RE4 remake's crouch walk (its own upper body)
uint32_t DualIdleMotion();                 // dual_pistols.cpp: the pose with two guns out of the aim (0: not dual)
void Player1Direction(float& forward, float& left);  // below: the direction held
uint32_t DualMoveMotion(bool running);     // dual_pistols.cpp: moving with two guns (RE6's run's or walk's upper body)
bool DualRunLegs(uint32_t motion);         // dual_pistols.cpp: the spray run put for the handgun run (two guns)
bool Player1StaminaOutPose();              // stamina.cpp: the red arc filling with RE6's stamina-out pose chosen

bool MouseLaserNow();  // below: the mouse through the pad's aim this frame (the reload turn research)
namespace {
// An order to the partner (user, 2026-11-24: "the partner button on the pad also gets me off the turret and Chris freezes giving his order:
// he must move while he gives it"): action 0x81 with pl00action 0x82 / 0x83 on layer 0 (both orders recorded live, layer 6 0x450 / 0x453).
bool PartnerOrderPlaying(uintptr_t p) {
    uint32_t action = 0, motion = 0;
    return p && mem::Read(p + 0x10E0, action) && action == 0x81 && mem::Read(p + 0x384, motion) &&
           ((motion & 0xFFFF) == 0x182 || (motion & 0xFFFF) == 0x183);
}

// The actions Chris may walk through (strafing, facing where he faces).
bool WalkAction(uint32_t action, uintptr_t p = 0) {
    switch (action) {
    case 0x1B: case 0x1C: case 0x1D: case 0x1E:            // aim begin / loop / end, fire (grenade throws too)
    case 0x1F: case 0x20: case 0x21:                        // reload, weapon change
    case 0x22: case 0x23: case 0x24: case 0x25: case 0x26:  // knife aim (and the quick knife)
    case 0x27:                                              // knife attack
    case 0x5F: case 0x60: case 0x61: case 0x62:             // healing (0x5F / 0x60 recorded: health rose in 0x5F)
        return true;
    case 0x81:  // the moves' carrier: only the parry's Wesker guard (user, 2026-10-23: not the knife slash or the throw). Leon's perfect
                // parry no longer (user, 2026-11-17: "Chris strafes as if he aimed during the counter": from 15 % a move cuts it instead,
                // RE6's locomotion then - wesker_moves.cpp TickAimCancel).
        return WeskerGuardPlaying() || RepairReload(action) || PartnerOrderPlaying(p);
    default:
        return false;
    }
}

// Mouse turning where the game ignores the mouse (user, 2026-10-20: reload and weapon change kept Chris facing the
// same way). The raw mouse counts (hooks::TakeRawMouseX) turn his yaw P+0x2A10 and the unit quaternion +0x40 by the
// game's own ratio, learned while the game turns him itself in the aim (least squares of yaw change on counts).
// The orders to the partner as a reload (user, 2026-11-24: "I can move during the partner orders now, but the RE6 movement is cut during the
// action"): the RE6 mode's kept camera and free movement through them. p: the player (player 1 by default).
bool MouseIgnored(uint32_t action, uintptr_t p = 0) {
    return action == 0x1F || action == 0x20 || action == 0x21 || (action >= 0x5F && action <= 0x62) || RepairReload(action) ||
           (action == 0x81 && PartnerOrderPlaying(p ? p : actors::Player(0)));
}
// The speed being moved at during such an action left to the game in the RE6 locomotion's settings (below).
bool KeptStrafes(uintptr_t p, uint32_t action);
bool KeptStrafesP2(uintptr_t p, uint32_t action);

double g_sxy = 0.0, g_sxx = 0.0;
// "Déplacement selon la direction (RE6)": the camera kept where it looked through a reload, weapon change, heal or dodge
// (render thread). Through a reload, weapon change or heal (MouseIgnored) he moves as in the RE6 mode (user, 2026-10-25:
// "I strafe as in the aim, not the free movement I asked for", the same for weapon changes and heals): walking turns him
// to his direction (TickAimWalk) and the mouse / right stick turn the camera alone.
bool g_locoKeeping = false;
std::atomic<float> g_locoTurnSpeed{ 720.0f };  // degrees per second ("Déplacement selon la direction (RE6)")
void SetBodyYaw(uintptr_t p, float yaw);  // below: the body only (quaternion, P+0x1024)
long g_cameraDx = 0;  // raw mouse counts TickMouseTurn took, for the RE6 locomotion's camera (render thread)
bool g_boatCamera = false;  // TickBoatCamera: the airboat's driver turns the camera (render thread; takes the mouse)
float g_prevYaw = 0.0f;
bool g_havePrev = false;

float Wrap(float a) {
    while (a > 3.14159265f) a -= 6.2831853f;
    while (a < -3.14159265f) a += 6.2831853f;
    return a;
}

// Chris's facing is the unit quaternion +0x40 (P+0x1024 holds the same angle). P+0x2A10 is the mouse's aim yaw: with a
// pad it stays where it was (recorded 2026-10-20: 0.00 in a pad aim that turned him 0.17 rad, -0.20 in a run at
// +0.04). Turning from it snapped Chris back to that old angle (user: "il se recentre dans une direction").
float QuatYaw(uintptr_t p) {
    float q[4]{};
    if (!mem::SafeRead(reinterpret_cast<void*>(p + 0x40), q, sizeof(q))) return 0.0f;
    return Wrap(2.0f * std::atan2(q[1], q[3]));
}

// On a moving platform (3-3's boat, the mine cart before the caves: his parent [P+0x18] carries him) the quaternion +0x40
// and P+0x2A10 are relative to it, P+0x1024 and the aim camera's yaw P+0x2A24 are the world's (recorded on the boat
// without the trainer's camera options, 2026-10-29: the aim start copies P+0x1024 into P+0x2A24). The trainer wrote the
// platform's angle into both: the aim turned him by the boat's heading ("a half turn at each aim", user). The parent's
// share: the facing (Z row) of his world matrix (+0xA0..+0xD0) minus his local matrix's (+0x60..+0x90); 0 on the ground.
float ParentYaw(uintptr_t p) {
    float world[3]{}, local[3]{};
    if (!mem::SafeRead(reinterpret_cast<void*>(p + 0xC0), world, sizeof(world)) ||
        !mem::SafeRead(reinterpret_cast<void*>(p + 0x80), local, sizeof(local)))
        return 0.0f;
    const float w = std::atan2(world[0], world[2]), l = std::atan2(local[0], local[2]);
    return w == w && l == l ? Wrap(w - l) : 0.0f;
}

// The aim camera's yaw for a platform-relative `yaw`.
void WriteAimYaw(uintptr_t p, float yaw) { mem::Write(p + 0x2A24, Wrap(yaw + ParentYaw(p))); }

void SetYaw(uintptr_t p, float yaw) {
    yaw = Wrap(yaw);
    mem::Write(p + 0x2A10, yaw);
    mem::Write(p + 0x1024, Wrap(yaw + ParentYaw(p)));
    const float quat[4] = { 0.0f, std::sin(yaw * 0.5f), 0.0f, std::cos(yaw * 0.5f) };
    mem::SafeWrite(reinterpret_cast<void*>(p + 0x40), quat, sizeof(quat));
}

float TurnPerCount() {
    if (g_sxx < 2000.0) return -0.0025f;  // not learned yet: about 140 degrees per inch at 800 dpi, right = clockwise
    return static_cast<float>(g_sxy / g_sxx);
}

// Research (user, 2026-10-21: twice the mouse turned Chris extremely slowly for a few seconds during a reload): the
// ratio used on entering an ignored action, and per ignored action the counts received and the turn given.
uint32_t g_turnAction = 0;
long g_turnCounts = 0;
float g_turnGiven = 0.0f, g_turnStartYaw = 0.0f;
DWORD g_turnSince = 0;

void LogMouseTurn(uintptr_t p, uint32_t action, long dx, float delta) {
    if (MouseIgnored(action)) {
        if (action != g_turnAction) {
            g_turnAction = action;
            g_turnCounts = 0;
            g_turnGiven = 0.0f;
            g_turnStartYaw = QuatYaw(p);
            g_turnSince = GetTickCount();
            LOG("mouse turn: action %X, ratio %.5f per count (learned on %.0f, sxy %.4f)", action, TurnPerCount(), g_sxx, g_sxy);
        }
        g_turnCounts += dx;
        g_turnGiven += delta;
        return;
    }
    if (g_turnAction)
        LOG("mouse turn: action %X over after %u ms: %ld counts, turn given %.3f rad, body turned %.3f rad",
            g_turnAction, GetTickCount() - g_turnSince, g_turnCounts, g_turnGiven, Wrap(QuatYaw(p) - g_turnStartYaw));
    g_turnAction = 0;
}

// Research (user, 2026-11-10 23:24: "a strange camera snap at the reload", "it did it several times"; logged: the body turned by
// 130-150 degrees more than the mouse gave in some reloads): Chris's body yaw turned by someone else than this tick since its last
// frame (over 3 degrees), in the actions whose mouse turn is the trainer's and on the frames entering / leaving them, with the yaws
// the game keeps: P+0x2A10 the mouse's, P+0x2A24 the aim's, P+0x1024 the world's, input +0x4B4 the aim's free zone.
uintptr_t InputBlock(uintptr_t p);  // below
float g_reloadBodyAfter = 0.0f;
uint32_t g_reloadPrevAction = 0;
bool g_reloadHave = false;
void LogReloadTurn(uintptr_t p, uint32_t action) {
    const float body = QuatYaw(p);
    const bool ignored = MouseIgnored(action), edge = g_reloadHave && action != g_reloadPrevAction &&
                                                      (ignored || MouseIgnored(g_reloadPrevAction));
    const float moved = g_reloadHave ? Wrap(body - g_reloadBodyAfter) : 0.0f;
    if (edge || (ignored && std::fabs(moved) > 0.05f)) {
        float mouseYaw = 0.0f, aimYaw = 0.0f, world = 0.0f, zone = 0.0f;
        mem::Read(p + 0x2A10, mouseYaw);
        mem::Read(p + 0x2A24, aimYaw);
        mem::Read(p + 0x1024, world);
        if (const uintptr_t input = InputBlock(p)) mem::Read(input + 0x4B4, zone);
        constexpr float kDeg = 57.2957795f;
        LOG("reload turn research: action %X (was %X): body %.0f deg, turned %+.1f by another since the last frame; mouse yaw %.0f, "
            "aim yaw %.0f, world %.0f, zone %.1f; RE6 keeping %d, mouse aim through the pad's %d",
            action, g_reloadPrevAction, body * kDeg, moved * kDeg, mouseYaw * kDeg, aimYaw * kDeg, world * kDeg, zone,
            g_locoKeeping ? 1 : 0, MouseLaserNow() ? 1 : 0);
    }
    g_reloadPrevAction = action;
}

void TickMouseTurn(uintptr_t p, uint32_t action) {
    LogReloadTurn(p, action);
    struct AfterTurn {
        uintptr_t p;
        ~AfterTurn() {
            g_reloadBodyAfter = QuatYaw(p);
            g_reloadHave = true;
        }
    } after{ p };
    const long dx = hooks::TakeRawMouseX();
    g_cameraDx += dx;
    float yaw = 0.0f;
    if (!mem::Read(p + 0x2A10, yaw)) return;
    LogMouseTurn(p, action, dx, MouseIgnored(action) ? TurnPerCount() * static_cast<float>(dx) : 0.0f);
    // Learned only from frames where the aim yaw moved: inside the aim's free zone the crosshair moves and the body
    // does not, and those frames dragged the ratio to a third (user, 2026-10-21: the reload turned extremely slowly;
    // logged -0.0007 per count instead of about -0.0025). Not during the RE6 quick shot, which turns Chris itself.
    const double dyaw = g_havePrev ? Wrap(yaw - g_prevYaw) : 0.0;
    if ((action == 0x1C || action == 0x1E) && g_havePrev && dx != 0 && std::fabs(dyaw) > 1e-5 && !QuickShotHoldsPlayer()) {
        g_sxy = g_sxy * 0.995 + dyaw * dx;
        g_sxx = g_sxx * 0.995 + static_cast<double>(dx) * dx;
    } else if (MouseIgnored(action) && dx != 0) {
        const float delta = TurnPerCount() * static_cast<float>(dx);
        yaw = Wrap(QuatYaw(p) + delta);
        if (g_locoKeeping && !KeptStrafes(p, action)) {  // RE6 mode: the camera alone (his walking turns him)
            float camera = 0.0f;
            if (mem::Read(p + 0x2A10, camera)) mem::Write(p + 0x2A10, Wrap(camera + delta));
            yaw = QuatYaw(p);
        } else {
            SetYaw(p, yaw);
            // The aim camera (camera mode byte +0x1B1, aim and aim + reload) follows the aim yaw P+0x2A24 (body + free
            // zone offset, recorded 2026-10-20: 0.999 with the camera), not the body: turned by the same amount (user:
            // reloading while aiming turned Chris but not the camera).
            float aimYaw = 0.0f;
            if (mem::Read(p + 0x2A24, aimYaw)) mem::Write(p + 0x2A24, Wrap(aimYaw + delta));
        }
    }
    g_prevYaw = yaw;
    g_havePrev = true;
}

// Side steps (user, 2026-10-20: strafing played the forward walk): walk_l 0x03 = 0x50C, walk_r 0x04 = 0x50D (motions.log).
constexpr uint32_t kWalk = 0x501, kWalkBack = 0x507, kWalkLeft = 0x50C, kWalkRight = 0x50D;
constexpr uint32_t kLegLayer = 7;
constexpr uint8_t kLowerPelvisId = 0x0F;

std::atomic<float> g_speed{ 120.0f };  // units (cm) per second

// Running (user, 2026-10-20): the run button (game button 0x04) held while moving forward plays the run 0x504 (layer
// 0 of run 0x05) on the legs at the run speed (the game's run: ~426 units/s, walk ~172, recorded). One option for the
// actions out of aim (reload, weapon change, healing...: with an aim button held Chris still walks), another for the
// aim itself (aim start / loop, fire, knife). The game has no side / back run: those directions keep walking.
constexpr uint32_t kRun = 0x504;
std::atomic<bool> g_actionRun{ false }, g_aimRun{ false };
std::atomic<float> g_runSpeed{ 426.0f };

bool AimAction(uint32_t action) {
    switch (action) {
    case 0x1B: case 0x1C: case 0x1E: case 0x22: case 0x23: case 0x25: case 0x26: case 0x27:
        return true;
    default:
        return false;
    }
}

// Run toggle and sprint (user, 2026-10-20). Toggle: a short press of the run button starts running, another one stops
// it; meanwhile the run button reads as held (ForceRunHeld, pad query 3). Sprint (with the toggle): holding the run
// button longer than 250 ms sprints until it is released (the run goes on): the plain run 0x05 gets the unit time
// scale +0xFD4 (1.0, as the chainsaw speed) times the factor (faster legs, faster root motion), the runs during
// actions their speed times the factor. +0x3A4 (player speed) is left to "Vitesse - Joueur 1", which writes it.
// The animation is the plain run until a RE6 sprint motion is imported.
std::atomic<bool> g_toggleRun{ false }, g_sprintOn{ false };
std::atomic<bool> g_p2PadRunReal{ false };  // player 2 played by a person, on a pad: its real run bit (AfterMaskBuild)
std::atomic<bool> g_p2Running{ false };     // its run toggle on (AfterMaskBuild keeps its run bit)
std::atomic<bool> g_p2Keyboard{ false };    // it plays on the keyboard (AfterMaskBuild: its run bit kept whatever the stick, as player 1's)
std::atomic<float> g_sprintFactor{ 3.0f };
bool g_running = false, g_sprinting = false;
// The run press the RE6 locomotion took for its quick turn (back + run): it neither stops nor starts the run toggle
// (user, 2026-10-24: running toward the camera, the quick turn's tap walked him, then "back" walked him back).
bool g_runPressQuickTurn = false;
float g_savedTimeScale = 1.0f;
uintptr_t g_scaledPlayer = 0;
bool g_walkOn = false;  // "Marcher pendant les actions" enabled

// Gamepad (user, 2026-10-20: walking during actions and the run toggle only read the keyboard). With a pad the player
// reads the left stick from its input block (input = [P+0x2D64]+0x220: +0x410 x, right = +1, +0x414 y, forward = +1,
// recorded, also while aiming) and the run button only through the held mask input+0x51C (bit 0x4000; the pad never
// goes through the button queries), built every frame by VA 0xC6E150 (thiscall, ecx = input+0x4E8, mask [ecx+0x34])
// from the raw pad mask. Its call at VA 0xB8A6FE is redirected: the real run bit is read there and set while the run
// toggle runs. "Pad in use" = VA 0x799AF0 (sBioPad [RVA 0xE49C40], the player's pad P+0x2D9C).
bool PadInUse(uintptr_t p) {
    uint8_t pad = 0;
    uintptr_t bioPad = 0;
    if (!p || !mem::Read(p + 0x2D9C, pad) || !mem::Read(reinterpret_cast<uintptr_t>(mem::Rva(0xE49C40)), bioPad) || !bioPad)
        return false;
    using PadInUseFn = bool(__fastcall*)(void* self, void* edx, int pad);
    __try {
        return reinterpret_cast<PadInUseFn>(mem::Rva(0x399AF0))(reinterpret_cast<void*>(bioPad), nullptr, pad);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool CameraYaw(float& yaw) {
    float eye[3]{}, pitch = 0;
    return CameraRay(eye, yaw, pitch);
}

uintptr_t InputBlock(uintptr_t p) {
    uintptr_t block = 0;
    return p && mem::Read(p + 0x2D64, block) && block ? block + 0x220 : 0;
}

std::atomic<bool> g_padRunReal{ false };
std::atomic<uint32_t> g_heldMask{ 0 };  // player 1's held mask as the game built it (before the run toggle's bit)

// Mouse-like pad aim, part of "Réticule à la manette" (user, 2026-10-20: no box of its own). Recorded: in a pad aim the
// right stick's horizontal part moves the weapon inside a free zone (offset input+0x450, degrees, copied to P+0x1954)
// and the camera only turns at its edge, so the centred crosshair was off the aim; up / down aims at once. Tried and
// dropped: turning Chris from the trainer (the camera lagged, the crosshair never turned green) and feeding the stick
// to the mouse code (input+0x6E8.., readers VA 0xB8AD71 / 0x845905 behind keyboard tests: left / right stopped
// moving). The zone's half width is the game parameter [RVA 0xDB27B4]+0x2AC (6.93), read at one place, VA 0xB87A27,
// which already uses 0 for one weapon kind (+0x24 == 3): it is 0 while a pad is in use.
std::atomic<bool> g_padMouseAim{ false };
float g_savedZone = 6.93f;
bool g_zoneZeroed = false;

void SetZoneZero(bool zero) {
    if (zero == g_zoneZeroed) return;
    uintptr_t params = 0;
    if (!mem::Read(reinterpret_cast<uintptr_t>(mem::Rva(0xDB27B4)), params) || !params) return;
    if (zero) {
        float zone = 0.0f;
        if (mem::Read(params + 0x2AC, zone) && zone > 0.5f) g_savedZone = zone;
        mem::Write(params + 0x2AC, 0.0f);
    } else {
        mem::Write(params + 0x2AC, g_savedZone);
    }
    g_zoneZeroed = zero;
}

bool Re6RunAnyDirection();  // below: the RE6 locomotion's own run

// With the run toggle on a pad, run only while the left stick points forward (user, 2026-10-20: the game's pad run
// steers with the left stick, tank-like, and ignores the right stick): sideways / backwards Chris walks and strafes
// as on the keyboard. The stick of the previous frame (input +0x410 x, +0x414 y, relative to the camera). Not when
// the RE6 locomotion runs (user, 2026-10-26: back with the toggle, "the camera bugs and Chris does not know whether to
// turn round or run backwards"): its run goes every way, and this test, which reads the stick it forces, flipped it
// every frame with the game's walk (trainer.log: "on (action 8)" / "speed 0 left to the game").
bool StickRunsForward(uintptr_t input) {
    if (!PadInUse(actors::Player(0))) return true;  // keyboard: the run key's own behaviour
    float stick[2]{};
    if (!mem::SafeRead(reinterpret_cast<void*>(input + 0x410), stick, sizeof(stick))) return false;
    if (Re6RunAnyDirection()) return std::hypot(stick[0], stick[1]) > 0.3f;
    return stick[1] > 0.3f && stick[1] >= 0.7f * std::fabs(stick[0]);
}
void* g_maskBuild = nullptr;  // VA 0xC6E150
mem::Patch* g_maskCall = nullptr;

uint32_t g_shotAdded = 0;  // bits the quick shots / fire key added to the previous frame's mask

void __cdecl AfterMaskBuild(uintptr_t object) {
    // Player 2's pad (a person in local co-op): its real run bit read, its own run toggle kept on.
    if (Player2Local()) {
        const uintptr_t p2 = actors::Player(1), input2 = InputBlock(p2);
        uint32_t held2 = 0;
        if (input2 && object == input2 + 0x4E8 && mem::Read(object + 0x34, held2)) {
            AimWalkGameStepP2();
            g_p2PadRunReal = (held2 & 0x4000) != 0;
            float stick[2]{};
            // On the keyboard its run key's own behaviour (as player 1's StickRunsForward), on a pad only with the stick forward.
            const bool runs = g_p2Running.load(std::memory_order_relaxed) && !PlayerInventoryOpen(1) &&
                              (g_p2Keyboard.load(std::memory_order_relaxed) ||
                               (mem::SafeRead(reinterpret_cast<void*>(input2 + 0x410), stick, sizeof(stick)) && stick[1] > 0.3f &&
                                stick[1] >= 0.7f * std::fabs(stick[0])));
            if (runs && !(held2 & 0x4000)) mem::Write<uint32_t>(object + 0x34, held2 | 0x4000);
            return;
        }
    }
    const uintptr_t input = InputBlock(actors::Player(0));
    uint32_t held = 0;
    if (!input || object != input + 0x4E8 || !mem::Read(object + 0x34, held)) return;
    AimWalkGameStep();
    g_padRunReal = (held & 0x4000) != 0;
    PadMouseWayStep(object);
    // RT kept from the game out of aim (quick_knife.cpp: "RT ne localise plus le partenaire", "Couteau rapide (touche)")
    // is still the fire for the trainer's readers (user, 2026-11-06: "Tir sans viser" and the RE6 parry on the pad).
    // RT pressed by "Localiser le partenaire (touche)" is the game's only (user, 2026-11-07: "Tir sans viser" fired with
    // it): its fire bits off for the trainer's readers, unless RT is really held.
    const uint32_t seen = (hooks::PadInjectedButtons() & 0x20000) && !hotkeys::Held(hotkeys::kPadRT) ? held & ~0x8100u : held;
    g_heldMask = seen | ((hooks::PadHiddenButtonsHeld() & 0x20000) ? 0x8100u : 0u);
    // Zero free zone tried and dropped (user, 2026-10-20: the pad camera still lags behind Chris, up / down too, and the
    // crosshair never turns green; tried again 2026-11-06 with the camera's basis on the body: Chris never trailed the
    // camera as with the mouse): the zone stays the game's. SetZoneZero is kept for later research.
    SetZoneZero(false);
    uint32_t out = held;
    // Not in the inventory (its buttons there are the grid's).
    if (g_running && g_toggleRun.load(std::memory_order_relaxed) && StickRunsForward(input) && !Player1InventoryOpen())
        out |= 0x4000;
    // The quick shots and the fire key on a pad (user, 2026-10-23: they did nothing there; a pad's buttons only reach
    // the game through this mask: aim 0x800, fire 0x8000 | 0x100, knife aim 0x400, recorded). A bit they add is also a
    // new press for the game: its trigger mask (+0x3C) was built from the real buttons.
    const uint32_t before = out;
    QuickShotPadMask(out);
    const uint32_t added = out & ~before;
    if (const uint32_t pressed = added & ~g_shotAdded) {
        uint32_t trigger = 0;
        if (mem::Read(object + 0x3C, trigger)) mem::Write<uint32_t>(object + 0x3C, trigger | pressed);
    }
    g_shotAdded = added;
    if (out != held) mem::Write<uint32_t>(object + 0x34, out);
}

__declspec(naked) void MaskBuildStub() {
    __asm {
        push ecx                    // the mask object, kept for AfterMaskBuild
        call dword ptr [g_maskBuild]
        call AfterMaskBuild
        add esp, 4
        ret
    }
}

// An earlier instance's stub left at the mask builder's call (not the game's call, not into the game's code; 2026-11-24 12:10: the game
// crashed in "RE5Trainer_..._unloaded" +0xCA1D0 = MaskBuildStub once that instance's module went away): the game's call put back - at this
// instance's start (RegisterMovement) and before its own hook.
void RepairStaleMaskCall() {
    if (g_maskCall && g_maskCall->IsApplied()) return;  // ours
    uint8_t* site = mem::Rva(0x78A6FE);
    int32_t rel = 0;
    if (site[0] != 0xE8 || !mem::Read(reinterpret_cast<uintptr_t>(site + 1), rel) || site + 5 + rel == mem::Rva(0x86E150) ||
        mem::IsGameCode(site + 5 + rel))
        return;
    uint8_t call[5] = { 0xE8 };
    const int32_t game = static_cast<int32_t>(reinterpret_cast<uintptr_t>(mem::Rva(0x86E150)) - reinterpret_cast<uintptr_t>(site + 5));
    std::memcpy(call + 1, &game, sizeof(game));
    const bool ok = mem::WriteCode(site, call, sizeof(call));
    LOG("pad mask: an earlier instance's call (to %p) left at the site: the game's put back (%s)", static_cast<void*>(site + 5 + rel),
        ok ? "ok" : "FAILED");
}

bool EnsureMaskHook() {
    // Never once the unload began (an instance's stub stayed at the site after its unload: RepairStaleMaskCall).
    if (Stopping()) return false;
    if (g_maskCall) return g_maskCall->IsApplied() || g_maskCall->Apply();
    RepairStaleMaskCall();
    uint8_t* site = mem::Rva(0x78A6FE);
    int32_t rel = 0;
    if (site[0] != 0xE8 || !mem::Read(reinterpret_cast<uintptr_t>(site + 1), rel) || site + 5 + rel != mem::Rva(0x86E150)) {
        LOG("pad mask: unexpected call %s", mem::Hex(site, 5).c_str());
        return false;
    }
    g_maskBuild = mem::Rva(0x86E150);
    const int32_t stub = static_cast<int32_t>(reinterpret_cast<uintptr_t>(&MaskBuildStub) - reinterpret_cast<uintptr_t>(site + 5));
    std::vector<uint8_t> original(site, site + 5), patched = { 0xE8 };
    for (int i = 0; i < 4; ++i) patched.push_back(static_cast<uint8_t>(stub >> (8 * i)));
    g_maskCall = new mem::Patch("pad mask", site, original, patched);
    return g_maskCall->Apply();
}

// Taken back once neither option needs it.
std::atomic<bool> g_parryMask{ false };      // the parry reads the pad's held mask
std::atomic<bool> g_quickShotMask{ false };  // the quick shots and the fire key write it
std::atomic<bool> g_groundRollMask{ false };  // the ground roll reads the pad's real run bit

void ReleaseMaskHook() {
    if (g_maskCall && !g_walkOn && !g_toggleRun.load(std::memory_order_relaxed) &&
        !g_padMouseAim.load(std::memory_order_relaxed) && !g_parryMask.load(std::memory_order_relaxed) &&
        !g_quickShotMask.load(std::memory_order_relaxed) && !g_groundRollMask.load(std::memory_order_relaxed) &&
        !PadMouseWayWanted())
        g_maskCall->Restore();
}

// The base is always 1.0 (the uWork constructor's value, never changed by the game): reading it back took another
// option's raised scale for the base (user, 2026-10-20: a pickup during a sprint left Chris at x1.8, and sprints at
// x1.8 x the factor).
void SetSprintScale(uintptr_t p, bool on) {
    if (on && g_scaledPlayer != p) {
        g_savedTimeScale = 1.0f;
        g_scaledPlayer = p;
    }
    if (on) {
        mem::Write(p + 0xFD4, g_savedTimeScale * g_sprintFactor.load(std::memory_order_relaxed));
    } else if (g_scaledPlayer) {
        if (g_scaledPlayer == actors::Player(0)) mem::Write(g_scaledPlayer + 0xFD4, g_savedTimeScale);
        g_scaledPlayer = 0;
    }
}

void StopToggleRunP2(uintptr_t p2);  // below
void StopToggleRun() {
    StopToggleRunP2(Player2Local() ? actors::Player(1) : 0);
    g_running = false;
    g_sprinting = false;
    ForceRunHeld(false);
    SetSprintScale(0, false);
}

// The right stick turns Chris during the run (0x05) on a pad, as the mouse does on the keyboard: the game ignores it
// there. Recorded (2026-10-20): the right stick (input +0x420 x, right = +1) turns the pad camera by about -2.75 rad/s
// at full tilt; the same rate on Chris's yaw P+0x2A10 and the unit quaternion +0x40, the camera follows him.
void TickPadRunTurn(uintptr_t p, uint32_t action) {
    static LARGE_INTEGER last{};
    LARGE_INTEGER now{}, freq{};
    QueryPerformanceCounter(&now);
    QueryPerformanceFrequency(&freq);
    float dt = last.QuadPart ? static_cast<float>(now.QuadPart - last.QuadPart) / static_cast<float>(freq.QuadPart) : 0.0f;
    last = now;
    if (dt > 0.1f) dt = 0.1f;
    dt *= Player1TimeSpeed();
    const uintptr_t input = InputBlock(p);
    float rx = 0.0f;
    if (action != 0x05 || !input || !PadInUse(p) || !mem::Read(input + 0x420, rx) || std::fabs(rx) < 0.2f) return;
    SetYaw(p, QuatYaw(p) - 2.75f * rx * dt);
}

// Player 2 played by a person (local co-op; user, 2026-11-19: "no sprint, no run toggle for Sheva"): the same run toggle and sprint on
// player 2's own device (its pad index P+0x2D9C: its keys through the game's queries, which the trainer never rewrites for it; on a pad
// its mask's run bit, AfterMaskBuild), its own state, its own time scale. Not the stamina (player 1's) nor RE6's sprint motion yet.
struct RunState {
    bool running = false, sprinting = false, was = false, toggledOn = false, sprinted = false, scaled = false;
    DWORD start = 0;
};
RunState g_p2Run;
void StopToggleRunP2(uintptr_t p2) {
    if (g_p2Run.scaled && p2) mem::Write(p2 + 0xFD4, 1.0f);
    g_p2Run = {};
    g_p2Running = false;
    ForceRunHeldPad(-1);
    SetKeyboardPlayer2Runs(false);
}
void TickToggleRunP2() {
    static uintptr_t last = 0;
    const uintptr_t p2 = actors::InGame() && Player2Local() ? actors::Player(1) : 0;
    uint32_t action = 0;
    uint8_t pad = 0;
    if (!p2 || p2 != last || !mem::Read(p2 + 0x10E0, action) || !mem::Read(p2 + 0x2D9C, pad) || pad > 3) {
        StopToggleRunP2(p2 == last ? p2 : 0);
        last = p2;
        return;
    }
    RunState& s = g_p2Run;
    const bool key = PadInUse(p2) ? g_p2PadRunReal.load(std::memory_order_relaxed) : RawButtonHeld(0x04, pad);
    const DWORD now = GetTickCount();
    if (key && !s.was) {
        s.start = now;
        s.sprinted = false;
        s.toggledOn = !s.running;
        s.running = true;
    }
    s.sprinting = key && g_sprintOn.load(std::memory_order_relaxed) && now - s.start >= 250 && StaminaAllowsP2();
    if (s.sprinting) s.sprinted = true;
    if (!key && s.was && !s.sprinted && !s.toggledOn) s.running = false;  // a short press while running stops it
    if (action == 0x80000000 && s.running) s.running = s.sprinting = false;  // the run button lets go of an event's grab
    s.was = key;
    g_p2Running = s.running;
    g_p2Keyboard = !PadInUse(p2);
    ForceRunHeldPad(s.running ? pad : -1);
    SetKeyboardPlayer2Runs(s.running && g_p2Keyboard.load(std::memory_order_relaxed));
    const bool scale = s.sprinting && action == 0x05;
    if (scale) {
        mem::Write(p2 + 0xFD4, g_sprintFactor.load(std::memory_order_relaxed));
        s.scaled = true;
    } else if (s.scaled) {
        mem::Write(p2 + 0xFD4, 1.0f);
        s.scaled = false;
    }
}

void TickToggleRun() {
    TickToggleRunP2();
    static bool was = false, toggledOn = false, sprinted = false;
    static DWORD start = 0;
    const uintptr_t p = actors::InGame() ? actors::Player(0) : 0;
    uint32_t action = 0;
    if (!p || !mem::Read(p + 0x10E0, action)) {
        StopToggleRun();
        was = false;
        return;
    }
    const bool key = PadInUse(p) ? g_padRunReal.load(std::memory_order_relaxed)
                                 : RawButtonHeld(0x04, -1) || RawButtonHeld(0x04, Player1Pad());
    const DWORD now = GetTickCount();
    if (key && !was) {
        start = now;
        sprinted = false;
        toggledOn = !g_running;
        g_running = true;
    }    // Only the plain run sprints: not during actions (the scale below is for the run 0x05 alone) nor while dying (user).
    const bool wasSprinting = g_sprinting;
    // No sprint while the stamina's red arc fills (user, 2026-10-26: "cut the sprint when the stamina is empty").
    g_sprinting = key && g_sprintOn.load(std::memory_order_relaxed) && now - start >= 250 && !Player1Dying() &&
                  StaminaAllows();
    if (g_sprinting) sprinted = true;
    if (g_sprinting != wasSprinting && action == 0x05) Re6SprintChanged(p);  // re6_motions.cpp: the sprint motion now
    // The quick turn's press while walking does not turn the run on either (user, 2026-10-24).
    if (key && g_runPressQuickTurn && toggledOn) {
        g_running = false;
        toggledOn = false;
    }
    if (!key && was && !sprinted && !toggledOn && !g_runPressQuickTurn) g_running = false;  // a short press while running stops it
    if (!key) g_runPressQuickTurn = false;
    // The run button is also the one letting go of the objects held through an event (user, 2026-10-30: the laser
    // mirror's grab, uOmLaserMirror, was cancelled as soon as its cancel prompt showed): the toggled run ends there.
    if (action == 0x80000000 && g_running) {
        g_running = false;
        g_sprinting = false;
    }
    was = key;
    ForceRunHeld(g_running);
    SetSprintScale(p, g_sprinting && action == 0x05);
    TickPadRunTurn(p, action);
}

bool RunAllowed(uint32_t action) {
    const bool aiming = AimAction(action) || Player1AimHeld(true);
    if (aiming ? !g_aimRun.load(std::memory_order_relaxed) : !g_actionRun.load(std::memory_order_relaxed)) return false;
    if (PadInUse(actors::Player(0)))
        return g_padRunReal.load(std::memory_order_relaxed) || (g_running && g_toggleRun.load(std::memory_order_relaxed));
    return GameButtonHeld(0x04, Player1Pad()) || GameButtonHeld(0x04, -1);
}
bool g_moving = false;
bool g_walkLegs = false;  // the leg layer's motion is the walk during actions' (TickAimWalk)
// The hips too (user, 2026-11-17: "during the knife repair the legs lean diagonally, as if Chris's root were shifted right from the legs"):
// when the action leaves the game's leg layers 3-5 empty (the trainer's moves, a weapon change), nothing else animates the hips - the
// walk's take them with the legs; under a reload the game's leg layers keep them.
bool g_walkHips = false;
struct LocoPhase {
    uint32_t motion = 0;  // layer 0's walk / run (its slot 0x01-0x06)
    float frame = 0.0f;
    ULONGLONG tick = 0;
};
LocoPhase g_lastLocoPhase;  // render thread
LocoPhase g_walkEnd;        // the walk during actions' legs when they were given back (WalkPhaseStart)
bool LocomotionAction(uint32_t action);  // below
uint32_t g_legMotion = 0;     // walk motion we put on layer 7
uint32_t g_legMirror = 0;     // the mode bit 0x100 the legs were set with (a left-handed player)
uint32_t g_savedMotion = 0;   // layer 7's own motion and mode
// Its weight (+0x24) when the ground's legs took it (Re6GroundLegs sets 1), given back with it (user, 2026-11-13, RE4 remake's crouch: "the
// rise is not clean, it snaps": the layer was left at full weight on the game's own motion); -1 none.
float g_savedWeight = -1.0f;
uint16_t g_savedMode = 0;
LARGE_INTEGER g_last{};
// The aim walk's move on the game thread (user, 2026-11-04: in the first person without the camera's easing, "it trembles
// walking while aiming"; recorded, research/fp_turns/jitter.txt: the eye against Chris jumped 1-1.5 cm on single
// frames): TickAimWalk runs with the overlay, out of step with the game's frames, so some frames got two steps and some
// none. The step is taken where the game takes its own walks' (user: "can't you let him walk normally?"): in player 1's
// update, when his pad mask is built (AfterMaskBuild, before his motions and his skeleton), by the game's frame time
// (sFps +0x24). Taken in the camera's view copy first (after his skeleton, by the clock's time): the body drawn and the
// eye were a step of irregular length apart, the hands jumped sideways in the first person (burst pictures, 2026-11-04).
// While it runs TickAimWalk only sets the velocity; without it, TickAimWalk moves him itself as before.
std::atomic<float> g_walkVx{ 0.0f }, g_walkVz{ 0.0f };  // cm a second
std::atomic<uintptr_t> g_walkPlayer{ 0 };
std::atomic<ULONGLONG> g_walkVelocityTick{ 0 }, g_walkGameStepTick{ 0 };

bool WalkStepsOnGameThread() {
    const ULONGLONG t = g_walkGameStepTick.load(std::memory_order_relaxed);
    return t && GetTickCount64() - t < 200;
}

void StopWalkVelocity() {
    g_walkVx = 0.0f;
    g_walkVz = 0.0f;
    g_walkVelocityTick = GetTickCount64();
}

uintptr_t LayerRecord(uintptr_t unit, uint32_t layer) { return unit + 0x380 + layer * 0xE0; }

// The native walk (user, 2026-11-04: "rather than moving him by hand, let him walk with the game's own movement"): the
// motion update (VA 0x59EAA0) moves a unit by its layers' root motion - each layer whose mode lacks bit 0x01 blends its
// root move into the sum by its weight (layer +0x14 x the position track's value +0xAC: track +0xA0; the turn: +0xB0
// / +0xBC), then P+0x30 += the sum (VA 0x5A041A) before the skeleton is made. The leg layer's position track is kept
// (it was emptied on 2026-10-15, when the forward walk played every direction and pushed him forward when strafing):
// the walks, side steps, back walk and run move him themselves, their turn track stays empty (the aim turns him).
// Off (2026-11-04): tried for the first person's tremble, which it did not change (the camera's cause: camera.cpp
// g_firstPersonFinalCtrl); the user asked for the trainer's own move back. Moved 162 cm a second sideways (0x50C).
// Kept for the diagonals (two leg layers' root moves blended by their weights) and the speed sliders (the layer's speed).
std::atomic<bool> g_nativeWalk{ false };

// The trainer's own SetMotion under way on this thread (dual_pistols.cpp's hook tells it from the game's requests).
thread_local int g_ownSetMotion = 0;

bool CallSetMotion(uintptr_t unit, uint32_t layer, uint32_t motion, float blend, uint32_t mode, float start) {
    using SetMotionFn = uint32_t(__fastcall*)(void* self, void* edx, uint32_t layer, uint32_t motion, float blend, float start,
                                              float speed, uint32_t mode);
    __try {
        reinterpret_cast<SetMotionFn>(mem::Rva(0x44CFF0))(reinterpret_cast<void*>(unit), nullptr, layer, motion, blend, start,
                                                         1.0f, mode);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SetMotion(uintptr_t unit, uint32_t layer, uint32_t motion, float blend, uint32_t mode, float start = 0.0f) {
    ++g_ownSetMotion;
    const bool ok = CallSetMotion(unit, layer, motion, blend, mode, start);
    --g_ownSetMotion;
    return ok;
}

// Joint indices of the lower-pelvis branch (legs), per skeleton.
std::vector<uint8_t> g_isLeg;
uintptr_t g_skeletonOf = 0;

// RE6's ground poses (Re6GroundLegs): the hips (bone 0, their height) with the legs on the leg layer, the aim's upper body kept.
bool g_groundLegs = false;
bool g_groundFull = false;  // the whole body from the layer (RE6's aiming poses), not the hips and legs only
bool g_groundRoot = false;  // the layer moves him by its own root (RE6's slide and dives under the aim)
// "Pose basse au pistolet (RE6)": the leg layer holds RE6's upper body over the game's own legs (MaskLegLayer keeps all but the hips and legs).
bool g_upperOverlay = false;
// quick_knife.cpp's RE6 quick shots: a whole-body motion on the leg layer (PlayShotLayer), its root's translation moving him.
bool g_shotLayer = false;
float g_shotLastFrame = 0.0f;  // its frame last seen (the keeper sets it again from there, never from 0)
std::vector<uint8_t> g_isGround;

bool LegJoints(uintptr_t p) {
    uintptr_t joints = 0;
    uint32_t count = 0;
    if (!mem::Read(p + 0x318, joints) || !joints || !mem::Read(p + 0x314, count) || count == 0 || count > 255) return false;
    if (g_skeletonOf == joints && g_isLeg.size() == count) return true;
    std::vector<uint8_t> parent(count), id(count);
    for (uint32_t i = 0; i < count; ++i)
        if (!mem::Read(joints + i * 0x90 + 5, parent[i]) || !mem::Read(joints + i * 0x90 + 7, id[i])) return false;
    g_isLeg.assign(count, 0);
    g_isGround.assign(count, 0);
    for (uint32_t i = 0; i < count; ++i)
        for (uint32_t j = i, guard = 0; j < count && guard < 64; j = parent[j], ++guard)
            if (id[j] == kLowerPelvisId) {
                g_isLeg[i] = 1;
                break;
            }
    for (uint32_t i = 0; i < count; ++i) g_isGround[i] = g_isLeg[i] || id[i] == 0;
    g_skeletonOf = joints;
    return true;
}

// Empties layer 7's slots for every joint outside the legs (as the game does for a joint without a track) and its root
// motion, once its motion is set up (the "changed" bit 2 of +0x08 is cleared by the update that fills the slots).
void MaskLegLayer(uintptr_t p) {
    const uintptr_t record = LayerRecord(p, kLegLayer);
    uint16_t motion = 0, flags = 0;
    uintptr_t slots = 0;
    if (!mem::Read(record + 4, motion) || motion != g_legMotion || !mem::Read(record + 8, flags) || (flags & 2) ||
        !mem::Read(record + 0xD8, slots) || !slots || !LegJoints(p))
        return;
    for (size_t i = 0; i < g_isLeg.size(); ++i) {
        if (g_groundLegs ? g_groundFull || g_isGround[i] : g_upperOverlay ? !g_isGround[i] : g_walkHips ? g_isGround[i] : g_isLeg[i]) continue;
        const uintptr_t slot = slots + i * 0x60;
        for (uintptr_t off : { 0x00u, 0x10u, 0x20u }) {
            mem::Write<uint32_t>(slot + off, 0);
            mem::Write(slot + off + 0xC, 0.0f);
        }
    }
    // Its root motion too (user, 2026-10-15: moving sideways went diagonally, the walk pushed forward): the layer's own
    // track types 3 / 4 (record +0xB0 / +0xA0, track pointer and value +0xC), filled by the same setup VA 0x59D8DF.
    for (uintptr_t off : { 0xA0u, 0xB0u }) {
        if (off == 0xA0u && !(g_upperOverlay && !g_groundLegs) &&
            (g_nativeWalk.load(std::memory_order_relaxed) || (g_groundLegs && g_groundRoot)))
            continue;  // his moves (see g_nativeWalk); never the low ready's
        mem::Write<uint32_t>(record + off, 0);
        mem::Write(record + off + 0xC, 0.0f);
    }
}

// The mask goes on in the very update that sets the layer up (user, 2026-10-15: a direction change flashed the walk on
// the whole body for a frame or two, the mask coming one frame late): the layer setup VA 0x59D760 (eax = model, ecx =
// motion, stack = layer, ret 4) has one caller, the motion update (call at VA 0x59D6E4); that call is redirected to
// LayerSetupStub, which calls it and then masks player 1's leg layer.
void* g_layerSetup = nullptr;  // VA 0x59D760

// RESIDENT EVIL requiem's aim postures (user, 2026-11-27 / 28: "the close aim near a wall or an enemy" - "Changer de posture selon la
// distance", "the draw animations in an option to change the aim after a struggle", "the leans by default, without an option", "the axe's
// guard and strike in place of the aim with an axe", "RE9's quick shot, unticking RE6's"), recorded live in RE9 (MODLOG "RE9 recorded
// live...") and converted by tools/make_re9_aims.py (DataDir motions re9_aim_<family>_<posture>.lmt, re6_motions.cpp Re9PostureMotion).
// RE5 aims the upper body with three layers the game blends by the camera's pitch (0 the middle, 1 / 2 its sides; bones 1-13), its legs on
// layers 3-5 (MODLOG "RE6 on the ground: aiming from it"). The first try played the postures on layer 6, the hand's grip: nothing showed
// (user, 2026-11-28: "nothing works"). Now each posture is the upper body three times (the middle and RE5's two pitches, the gun turned
// straight ahead over RE5's aiming hips) on layers 0-2, as RE6's ground aims are: the game's own requests there during a posture become
// ours (swaps.cpp's SetMotion hook, Re9PostureLayerMotion), its last ones given back at the end. The axe's guard has Leon's legs on the
// knife aim's leg layers 3-5 too (its holds only: the draw and the strike keep the game's, whose length is the action's).
enum class Posture { None, Close, Wall, LeanRight, LeanLeft, Draw, DrawClose, Quick, AxeGuard, AxeStrike, AxeCombo };
// re6_motions.cpp's lists: the firearms' 0-7, the axe's 0 guard / 1 strike / 2-3 theirs in the first person. The quick shot and the axe have
// RE9's first person's own motions (its Hfps lists, recorded for it - user, 2026-11-28: "we recorded the first person's variants on purpose"),
// taken while the trainer's first person is on ("Vue à la première personne", "Première personne pendant la visée", the doors).
int PostureList(Posture posture, bool fp) {
    switch (posture) {
    case Posture::Close: return 0;
    case Posture::Wall: return 1;
    case Posture::LeanRight: return 2;
    case Posture::LeanLeft: return 3;
    case Posture::Draw: return 4;
    case Posture::DrawClose: return 5;
    case Posture::Quick: return fp ? 7 : 6;
    case Posture::AxeGuard: return fp ? 2 : 0;
    case Posture::AxeStrike: return fp ? 3 : 1;
    case Posture::AxeCombo: return fp ? 5 : 4;
    default: return -1;
    }
}
// The frame of each firearm posture's end (list 0-5, its middle pitch) from which it only settles - under 4 degrees every 5 frames for every
// upper-body joint (measured 2026-11-30 on DataDir\motions\re9_aim_*.lmt; scratchpad end_settle2.py, MODLOG). The two-handed guns' left lean is
// their right one mirrored. 0: none.
float PostureEndSettle(int family, Posture posture) {
    static constexpr float kSettle[5][6] = {
        // close, wall, lean right, lean left, draw, draw close
        { 35, 27, 55, 56, 57, 64 },  // handgun
        { 57, 47, 50, 64, 90, 90 },  // smg
        { 47, 47, 63, 62, 66, 66 },  // rifle
        { 66, 45, 49, 62, 68, 68 },  // shotgun
        { 66, 48, 49, 62, 61, 61 },  // shotgun_short
    };
    if (family < 0 || family > 4) return 0.0f;
    if (posture == Posture::LeanLeft && family >= 1) posture = Posture::LeanRight;
    const int list = PostureList(posture, false);
    return list >= 0 && list < 6 ? kSettle[family][list] : 0.0f;
}
bool PostureHasFirstPerson(Posture posture) {
    return posture == Posture::Quick || posture == Posture::AxeGuard || posture == Posture::AxeStrike || posture == Posture::AxeCombo;
}
// Its own start and end (the quick shot's posture is its loop alone, the strike its pierce alone).
bool PostureHasStart(Posture posture) { return posture != Posture::Quick; }
bool PostureHasEnd(Posture posture) { return posture != Posture::Quick && posture != Posture::AxeStrike && posture != Posture::AxeCombo; }
const char* PostureName(Posture posture) {
    static const char* const kNames[] = { "none", "close", "wall", "lean right", "lean left", "draw", "draw close", "quick shot", "axe guard",
                                          "axe strike", "axe combo" };
    return kNames[static_cast<int>(posture)];
}
std::atomic<bool> g_closeAimOn{ false };            // "Changer de posture selon la distance (RE9)"
std::atomic<bool> g_drawAfterStruggleOn{ false };   // "Changer de visée après une lutte (RE9)"
std::atomic<bool> g_re9QuickShotOn{ false };        // "Quick shot (RE9)"
// The game thread's checks (CloseAimGameTick, every 100 ms while player 1 aims): an enemy near ahead, a wall ahead (near enough to lean out),
// a wall in front (near enough for the close aim), room right / left of it.
std::atomic<bool> g_closeNear{ false }, g_wallAhead{ false }, g_wallClose{ false }, g_roomRight{ false }, g_roomLeft{ false };
std::atomic<DWORD> g_closeNearSeen{ 0 };
std::atomic<bool> g_heldByEnemy{ false };          // game thread: player 1 held by an enemy's grab
std::atomic<DWORD> g_struggleEnded{ 0 };           // when an enemy's grab last let him go
std::atomic<DWORD> g_lastPlayerShot{ 0 };          // player.cpp's Fire hook: player 1's last shot
std::atomic<DWORD> g_quickAsked{ 0 };              // quick_knife.cpp: RE9's quick shot started (a shot asked in the aim's raise)
int g_closePhase = 0;                              // render thread: 0 off, 1 start, 2 loop, 3 end
Posture g_posture = Posture::None;
int g_postureFamily = -1;
// For the SetMotion hook (game thread): 0 no posture, 1 a firearm's, 2 the axe's; its motions on layers 0-2 and the axe's legs on 3-5.
std::atomic<int> g_postureActive{ 0 };
std::atomic<bool> g_postureQuick{ false };  // the quick shot's: the game's raise 0x1B left to it (quick_knife.cpp plays it to its end)
std::atomic<bool> g_postureStrike{ false };  // the axe's pierce: the game's request at its end is a new blow (attack held)
std::atomic<bool> g_postureLean{ false };    // a lean: Leon's legs on the aim's leg layers 3-5 too
std::atomic<bool> g_postureDraw{ false };    // the draw after a struggle: its own shots (phase 4), a pump's too
float g_leanApplied = 0.0f;                  // render thread: cm moved to his left by the lean (negative: right)
std::atomic<float> g_leanOffset{ 0.0f };     // the same for the game thread's probe (from where he stood before the step)
DWORD g_postureSince = 0;                    // when the posture last changed (a change held at least kPostureDwell)
DWORD g_drawUntil = 0;                       // the draw's one-handed aim until then (4 s after its start or its last shot)
// The axe's attacks (user, 2026-11-28: "a quick click does the axe's quick attacks, held the heavy one"): Leon's combo 1000 / 1001 / 1002
// (re9_aim_axe_combo.lmt's three phases, each cut after its blow) chained when the next comes within 0.7 s of the last one's end; the attack
// still held 0.2 s after its start: the heavy pierce (AxeStrike) instead.
int g_comboIndex = 0;
DWORD g_comboEndedAt = 0, g_attackStart = 0;
bool g_axeHeavy = false;
bool g_attackReleased = false;  // the attack button let go since this attack began (a click, not a hold)
DWORD g_leanTick = 0;
std::atomic<uint32_t> g_postureUpper[3]{}, g_postureLegs{ 0 };
// The game's own motions on layers 0-5 (read at the posture's start, then each of its requests there), given back at its end.
std::atomic<uint32_t> g_gameLayer[6]{}, g_gameMode[6]{};
DWORD g_aimStartTick = 0, g_quickUntil = 0, g_shotSeen = 0, g_strikeSince = 0;
bool g_wasAiming = false, g_drawThisAim = false, g_strikeRecovered = false;
bool g_postureFp = false;  // the posture's motions are its first person's

bool g_turnSteps = false;  // game thread: the first person's turn steps own the leg layer (see TurnSteps)

// The RE9 postures' legs on layer 3 (the game's whole-body raise / end there while our upper body holds layer 0): that layer kept to the
// hips and legs - its other joints' slots and its root motion emptied once it is set up, as MaskLegLayer does layer 7's (user, 2026-11-29:
// unmasked, the game's two-handed raise covered the draw's one-handed start - "two hands to one hand at once" - and froze the laser).
std::atomic<uint32_t> g_postureLegFill{ 0 };  // the motion put there (0: none)
DWORD g_fillFadeStart = 0;                      // the posture over: its weight going to 0 (TickLegFillFade), 0 not fading
void MaskPostureLegFill(uintptr_t p) {
    const uintptr_t record = LayerRecord(p, 3);
    uint16_t motion = 0, flags = 0;
    uintptr_t slots = 0;
    const uint32_t fill = g_postureLegFill.load(std::memory_order_relaxed);
    if (!fill || !mem::Read(record + 4, motion) || motion != (fill & 0xFFFF) || !mem::Read(record + 8, flags) || (flags & 2) ||
        !mem::Read(record + 0xD8, slots) || !slots || !LegJoints(p))
        return;
    for (size_t i = 0; i < g_isLeg.size(); ++i) {
        if (g_isLeg[i]) continue;
        const uintptr_t slot = slots + i * 0x60;
        for (uintptr_t off : { 0x00u, 0x10u, 0x20u }) {
            mem::Write<uint32_t>(slot + off, 0);
            mem::Write(slot + off + 0xC, 0.0f);
        }
    }
    for (uintptr_t off : { 0xA0u, 0xB0u }) {
        mem::Write<uint32_t>(record + off, 0);
        mem::Write(record + off + 0xC, 0.0f);
    }
}

// The fill held at its last frame (user, 2026-11-30: "leaving the close aim the legs jump"; logged: the game's 30-frame aim end 0x518 looped
// on layer 3 under RE9's 110-frame close end - the legs went back to the aim's stance every half second).
void HoldLegFill(uintptr_t p) {
    const uint32_t fill = g_postureLegFill.load(std::memory_order_relaxed);
    const uintptr_t record = LayerRecord(p, 3);
    uint16_t motion = 0;
    float frame = 0.0f, length = 0.0f, speed = 0.0f;
    if (!fill || !mem::Read(record + 4, motion) || motion != (fill & 0xFFFF) || !mem::Read(record + 0x18, frame) ||
        !mem::Read(record + 0x1C, length) || !mem::Read(record + 0x24, speed) || length < 3.0f)
        return;
    if (speed != 0.0f && frame >= length - 2.0f) {
        mem::Write(record + 0x18, length - 1.0f);
        mem::Write(record + 0x24, 0.0f);
    }
}

// The posture over: the fill's weight to 0 over 0.4 s, unless the game has put its own motion on layer 3 (a new action empties it).
void TickLegFillFade(uintptr_t p) {
    if (!g_fillFadeStart) return;
    const uint32_t fill = g_postureLegFill.load();
    const uintptr_t record = p ? LayerRecord(p, 3) : 0;
    uint16_t motion = 0;
    const float u = static_cast<float>(GetTickCount() - g_fillFadeStart) / 400.0f;
    if (!fill || !record || !mem::Read(record + 4, motion) || motion != (fill & 0xFFFF) || u >= 1.0f) {
        if (record && fill && motion == (fill & 0xFFFF)) mem::Write(record + 0x14, 0.0f);
        g_postureLegFill = 0;
        g_fillFadeStart = 0;
        return;
    }
    HoldLegFill(p);
    mem::Write(record + 0x14, 1.0f - u);
}

void __cdecl AfterLayerSetup(uintptr_t unit, uint32_t layer) {
    if ((g_moving || g_turnSteps) && layer == kLegLayer && unit == actors::Player(0)) MaskLegLayer(unit);
    if (layer == 3 && unit && unit == actors::Player(0) && g_postureLegFill.load(std::memory_order_relaxed)) MaskPostureLegFill(unit);
    if (layer == kLegLayer && unit && unit == actors::Player(1) && WalkP2Moving()) MaskLegLayerP2(unit);
}

__declspec(naked) void LayerSetupStub() {
    __asm {
        push eax                    // the model
        push dword ptr [esp + 8]    // the layer (return address, then ours)
        call dword ptr [g_layerSetup]
        pop eax
        push dword ptr [esp + 4]    // the layer
        push eax
        call AfterLayerSetup
        add esp, 8
        ret 4
    }
}

mem::Patch* g_setupCall = nullptr;

bool EnsureLayerSetupHook() {
    if (g_setupCall) return g_setupCall->IsApplied() || g_setupCall->Apply();
    uint8_t* site = mem::Rva(0x19D6E4);
    int32_t rel = 0;
    if (site[0] != 0xE8 || !mem::Read(reinterpret_cast<uintptr_t>(site + 1), rel) ||
        site + 5 + rel != mem::Rva(0x19D760)) {
        LOG("aim walk: unexpected layer setup call %s", mem::Hex(site, 5).c_str());
        return false;
    }
    g_layerSetup = mem::Rva(0x19D760);
    const int32_t stub = static_cast<int32_t>(reinterpret_cast<uintptr_t>(&LayerSetupStub) - reinterpret_cast<uintptr_t>(site + 5));
    std::vector<uint8_t> original(site, site + 5), patched = { 0xE8 };
    for (int i = 0; i < 4; ++i) patched.push_back(static_cast<uint8_t>(stub >> (8 * i)));
    g_setupCall = new mem::Patch("aim walk layer setup", site, original, patched);
    return g_setupCall->Apply();
}

// The next change of the leg layer blended over these frames instead of its usual 4 (10 for the restore): RE4 remake's crouch, sinking or
// rising progressively while he walks (user, 2026-11-13: "RE4 blends the descent or the rise with the walk"; wesker_moves.cpp).
std::atomic<float> g_nextLegBlend{ 0.0f };
// The ground legs' motion played mirrored on top of the player's own mirror (RE4 remake's crouched diagonals: the forward-left and back-
// right walks mirrored for forward-right and back-left; wesker_moves.cpp sets it around its call).
std::atomic<bool> g_legFlip{ false };
std::atomic<ULONGLONG> g_legBlendHoldUntil{ 0 };  // a long blend of the leg layer running until then (Re6GroundLegs)
}  // namespace
bool LegBlendHeld() { return GetTickCount64() < g_legBlendHoldUntil.load(std::memory_order_relaxed); }  // swaps.cpp
void LegLayerPrime(uintptr_t p);  // below
void NextLegBlend(float frames) { g_nextLegBlend = frames; }
void LegMirrorFlip(bool on) { g_legFlip = on; }
bool LegMirrorFlipped() { return g_legFlip.load(std::memory_order_relaxed); }  // swaps.cpp: the game's own requests on the layer
uint32_t Re4rCrouchMotion(uint16_t index, bool quiet);  // re6_motions.cpp: re4r_crouch.lmt on player 1 (13-16 the standing diagonals)
bool Re4rWalkDiagonalsOn();                             // wesker_moves.cpp: "Diagonales de marche (RE4 Remake)"
namespace {

void RestoreLegLayer(uintptr_t p) {
    if (!g_moving) return;
    // Back to the game's walk / run (user, 2026-11-17: the legs jumped at a weapon switch's end too - the game's run started at its own
    // step): layer 0's at the legs' step, as a part of their cycles.
    // Recorded (research/legs_bug/rec2.txt, 188.9 s): the game's walk on layer 0 comes after this (frame 0.8 for the legs' 36): its step
    // is the legs' when it asks it (WalkPhaseStart, the SetMotion hook).
    if (p && g_walkLegs) {
        uint16_t legs = 0;
        float legFrame = 0.0f;
        if (mem::Read(LayerRecord(p, kLegLayer) + 4, legs) && legs == (g_legMotion & 0xFFFF) && mem::Read(LayerRecord(p, kLegLayer) + 0x18, legFrame)) {
            g_walkEnd.motion = legs;
            g_walkEnd.frame = legFrame;
            g_walkEnd.tick = GetTickCount64();
        }
    }
    g_walkLegs = false;
    g_walkHips = false;
    g_moving = false;
    g_upperOverlay = false;
    uint16_t motion = 0;
    if (p && mem::Read(LayerRecord(p, kLegLayer) + 4, motion) && motion == g_legMotion) {
        const float blend = g_nextLegBlend.exchange(0.0f);
        SetMotion(p, kLegLayer, g_savedMotion, blend > 0.0f ? blend : 10.0f, g_savedMode);
    }
    if (p && g_savedWeight >= 0.0f) mem::Write(LayerRecord(p, kLegLayer) + 0x24, g_savedWeight);
    g_savedWeight = -1.0f;
    g_legMotion = 0;
}

// The pad's right stick where the game ignores it (user, 2026-10-24: during a reload the camera could not turn on a
// pad, the mouse did): the same actions as the mouse (MouseIgnored), Chris turned at the game's pad turn speed (2.75
// rad/s at full tilt, recorded), the aim yaw P+0x2A24 too (reload while aiming: the aim camera follows it).
void TickPadIgnoredTurn(uintptr_t p, uint32_t action, float dt) {
    if (!MouseIgnored(action) || !PadInUse(p)) return;
    const float rx = hooks::PadRightX();
    if (rx == 0.0f) return;
    const float delta = -2.75f * rx * dt;
    float camera = 0.0f;
    if (g_locoKeeping && !KeptStrafes(p, action)) {  // RE6 mode: the camera alone (his walking turns him)
        if (mem::Read(p + 0x2A10, camera)) mem::Write(p + 0x2A10, Wrap(camera + delta));
        return;
    }
    SetYaw(p, QuatYaw(p) + delta);
    float aimYaw = 0.0f;
    if (mem::Read(p + 0x2A24, aimYaw)) mem::Write(p + 0x2A24, Wrap(aimYaw + delta));
}

// "Pose basse au pistolet (RE6)" (user, 2026-11-09: "Leon's pose with the handgun to give to Chris: low ready in RE6, high ready for Chris in
// RE5"; "RE6 has no strafe: keep the original legs and pass only the upper body"): out of the aim with a handgun (idle, walking, running:
// actions up to 0x09, not sprinting, not on RE6's ground nor in a trainer move), RE6's HgA 01 (re6_evade.lmt 59, looped) on the leg
// layer for everything but the hips and legs, mirrored for a left-handed player; true while it holds the layer. Called by TickAimWalk
// ("Marcher pendant les actions" on), else every frame by TickLowReadyAlone.
// The same layer plays RE6's stamina-out pose while the red arc fills ("Endurance : pose d'épuisement de RE6", stamina.cpp; user, 2026-11-09:
// "not the injured pose, the lack of stamina pose"), whatever the weapon: re6_evade.lmt 60 (InA 01) standing, 61 (InA 37, RE6's jog's upper
// body) moving, in step with his legs: its frame from layer 0's share of its cycle + kTiredPhase (each foot most forward: RE6's BhA 36
// toe 23 at frame 10 / 50, toe 19 at 38; RE5's walk pl00wp06 01 at 53 / 60 and 23, its run 04 at 40 / 45 and 18: 0.31-0.38 later in RE6).
std::atomic<bool> g_lowReadyOn{ false };
constexpr uint16_t kLowReadySlot = 59, kTiredIdleSlot = 60, kTiredMoveSlot = 61;
// The low ready on a woman's skeleton (user, 2026-11-29: "the left hand goes through the gun and the right hand, for every woman"): RE6
// has one handgun list for all and places the support hand by IK; slot 59's arm turns fit Chris's arms, on Jill's / Sheva's narrower
// shoulders the left wrist sank 7.5 cm into the gun. Slot 75: the left arm solved for Jill's skeleton (tools/female_low_ready.py).
constexpr uint16_t kLowReadyWomanSlot = 75;
constexpr float kTiredMoveFrames = 50.0f;
constexpr float kTiredPhase = 0.34f;
constexpr float kDualMoveFrames = 46.0f, kDualMovePhase = 0.35f;  // the dual pistols' moving pose, RE6's run BhA 2C / 2D
constexpr float kDualWalkFrames = 60.0f;                          // their walk, RE5's with an item in hand (pl00wp06 01)

bool LowReadyItem(uint16_t id) {  // the handguns (inventory.cpp's group 1; not the magnums: RE6 holds them otherwise)
    switch (id) {
    case 0x0102: case 0x0110: case 0x0111: case 0x0112: case 0x011E: case 0x011F: case 0x0129:
        return true;
    default:
        return false;
    }
}

}  // namespace
// wesker_moves.cpp's walk diagonals: the low ready would show (its option, a handgun, upright and not out of stamina, one gun).
bool LowReadyPoseWanted(uintptr_t p) {
    uint8_t posture = 0;
    mem::Read(p + 0x1E2D, posture);
    return p && g_lowReadyOn.load(std::memory_order_relaxed) && LowReadyItem(PlayerHeldItem(p)) && posture == 0 && !Player1StaminaOutPose() &&
           !DualIdleMotion();
}
namespace {

// Sheva 1, Jill 2 (the imported women play on her), Excella 5, Rebecca 7: the women's low ready.
uint16_t LowReadySlotFor() {
    const int c = Player1CharacterIndex();
    return c == 1 || c == 2 || c == 5 || c == 7 ? kLowReadyWomanSlot : kLowReadySlot;
}

bool TickLowReady(uintptr_t p, uint32_t action) {
    // Not when he is hurt or dying (user, 2026-11-12: "the low pose overrides the dying pose: injured or dying, only the legs play it, the
    // upper body stays in the low pose"): the game's posture P+0x1E2D (0 normal, 1 hurt, 2 dying; dying.cpp) keeps its own upper body.
    uint8_t posture = 0;
    mem::Read(p + 0x1E2D, posture);
    // Crouched (RE4 remake's walk, user 2026-11-13: "the upper body still plays RE6's low pose"): its own whole body.
    const bool free = action <= 0x09 && !g_sprinting && !g_groundLegs && !PlayerInWeskerMove(p) && posture == 0 && !CrouchWalking();
    const bool tired = free && Player1StaminaOutPose();
    // Two guns (dual_pistols.cpp; user, 2026-11-13: "no idle animation when he does not aim"): RE6's pose with the dual pistols,
    // whatever "Pose basse au pistolet (RE6)" says.
    const uint32_t dualIdle = free && !tired ? DualIdleMotion() : 0;
    // The handgun's low ready also through the aim's end 0x1D and the weapon change's ready 0x21 (user, 2026-11-13: "letting go of the aim
    // or changing weapons, sometimes the high pose for a second": the game's high ready played there, the low one only after them, blended
    // in), standing only - walking there, "Marcher pendant les actions" has this layer for the legs.
    float heldForward = 0.0f, heldLeft = 0.0f;
    Player1Direction(heldForward, heldLeft);
    const bool lowExtra = (action == 0x1D || action == 0x21) && heldForward == 0.0f && heldLeft == 0.0f && !g_sprinting && !g_groundLegs &&
                          !PlayerInWeskerMove(p) && posture == 0 && !DualIdleMotion();
    const bool low = (free && !tired && dualIdle) ||
                     (((free && !tired) || lowExtra) && g_lowReadyOn.load(std::memory_order_relaxed) && LowReadyItem(PlayerHeldItem(p)));
    if (!tired && !low) {
        if (g_upperOverlay) RestoreLegLayer(p);
        return false;
    }
    // Moving with two guns (user, 2026-11-13: "the rest pose stays while moving, he does not swing his arms"): RE6's jog's upper body, in
    // step with his legs as the stamina-out one (the same RE6 cycle, BhA 36).
    const bool moving = (tired || dualIdle) && action >= 0x02 && action <= 0x08;
    // RE5's run or walk (user, 2026-11-13: "walking, he swings his arms as if he ran"): its base layer's motion, the weapon list's walks
    // 0x01-0x03 (60 frames) and runs 0x04-0x06 (45), else the action (0x05 and over: running).
    uint16_t baseMotion = 0;
    mem::Read(LayerRecord(p, 0) + 4, baseMotion);
    const uint32_t baseSlot = baseMotion & 0xFF;
    // With two guns the run there is the spray's (dual_pistols.cpp: re6_dual.lmt 42-44, not in bank 5): running too.
    const bool weaponList = (baseMotion >> 8) == 5 && baseSlot >= 0x01 && baseSlot <= 0x06;
    const bool running = DualRunLegs(baseMotion) || (weaponList ? baseSlot >= 0x04 : action >= 0x05);
    const uint32_t dualMove = dualIdle && moving ? DualMoveMotion(running) : 0;
    const uint32_t motion = dualIdle ? (dualMove ? dualMove : dualIdle)
                                     : Re6EvadeMotion(tired ? (moving ? kTiredMoveSlot : kTiredIdleSlot) : LowReadySlotFor());
    if (!motion || !EnsureLayerSetupHook()) return false;
    const uintptr_t record = LayerRecord(p, kLegLayer);
    uint16_t current = 0, mode = 0;
    mem::Read(record + 4, current);
    if (!g_moving) {
        mem::Read(record + 0xA, mode);
        g_savedMotion = current;
        g_savedMode = mode;
        g_moving = true;
        g_legMotion = 0;
    } else if (g_legMotion && current != (g_legMotion & 0xFFFF)) {  // the game put its own there: that one given back at the end
        mem::Read(record + 0xA, mode);
        g_savedMotion = current;
        g_savedMode = mode;
        g_legMotion = 0;
    }
    g_upperOverlay = true;
    uint8_t hand = 0;
    mem::Read(p + 0x1AF9, hand);
    const uint32_t mirror = hand == 1 ? 0x100u : 0u;
    if (g_legMotion != motion || g_legMirror != mirror) {
        g_legMotion = motion;
        g_legMirror = mirror;
        SetMotion(p, kLegLayer, motion, 12.0f, 0x40 | mirror);
        LOG("upper overlay: %s on (item %04X, action %X, motion %X)",
            tired ? (moving ? "RE6's stamina-out pose, moving" : "RE6's stamina-out pose")
            : dualIdle ? (dualMove ? (running ? "RE6's run with the dual pistols" : "RE5's item walk with the dual pistols") : "RE6's dual pistols' pose")
                       : "RE6's handgun low ready",
            PlayerHeldItem(p), action, motion);
    }
    MaskLegLayer(p);
    float speed = 1.0f;
    if (moving) {  // in step with his legs
        const uintptr_t base = LayerRecord(p, 0);
        float frame = 0.0f, length = 0.0f, baseSpeed = 1.0f;
        if (mem::Read(base + 0x18, frame) && mem::Read(base + 0x1C, length) && mem::Read(base + 0x24, baseSpeed) && length > 1.0f) {
            // Two guns running: RE6's run (46 frames, its feet 0.35 later in its cycle; re6_dual.lmt 34); walking, RE5's own walk with an
            // item in hand (re6_dual.lmt 41, pl00wp06 01: the handgun walk's 60-frame cycle, at its frame).
            const bool dualRun = dualMove && running, dualWalk = dualMove && !running;
            const float frames = dualRun ? kDualMoveFrames : dualWalk ? kDualWalkFrames : kTiredMoveFrames;
            const float shift = dualRun ? kDualMovePhase : dualWalk ? 0.0f : kTiredPhase;
            float phase = frame / length + shift;
            phase -= std::floor(phase);
            mem::Write(record + 0x18, phase * frames);
            speed = frames / length * baseSpeed;
        }
    }
    mem::Write(record + 0x24, speed);
    return true;
}

// Every frame when "Marcher pendant les actions" is off (TickAimWalk calls TickLowReady itself otherwise): the low ready and the stamina-out pose.
void TickLowReadyAlone() {
    if (g_walkOn || (!g_upperOverlay && !g_lowReadyOn.load(std::memory_order_relaxed) && !Player1StaminaOutPose() && !DualIdleMotion())) return;
    const uintptr_t p = actors::InGame() ? actors::Player(0) : 0;
    uint32_t action = 0;
    if (!p || !actors::OnFoot(p) || !mem::Read(p + 0x10E0, action)) {
        if (g_upperOverlay) RestoreLegLayer(p);
        return;
    }
    TickLowReady(p, action);
}

}  // namespace
bool NewWeaponAxes();  // new_weapons.cpp: the shared ids 0x0118 / 0x0128 are RE9's axes
uint32_t Re9PostureMotion(int family, int posture, uint16_t index);  // re6_motions.cpp: a posture's motion on player 1, 0 not there
bool Re9PostureRootAt(int family, int posture, uint16_t index, float frame, float (&out)[3]);  // re6_motions.cpp: its root's travel
bool FirstPersonOn();  // camera.cpp: the trainer's first person (its option, the first person in the aim, a door)
void LeanShoulder(int side);  // player.cpp: the camera on a lean's shoulder (0 none, 1 left, 2 right)
void TemporaryHand(int hand);  // player.cpp: player 1's hand for an RE9 lean (0 right, 1 left; -1 his own back)
int Player1OwnHand();          // player.cpp: his own hand (0 right, 1 left), whatever a lean holds
bool EnsurePlayerShotHooks();  // player.cpp: the guns' Fire hooks (player 1's shots noted: the draw's shots)
bool Player1AttackHeld();      // quick_knife.cpp: the attack button really held (the axe: a click or held)
void SetRe9AxeArmed(uintptr_t knife);  // wesker_moves.cpp: the axe's blade armed in RE9's pierce (the knife's flag test)
namespace {

// The weapon family of RE9's postures: 0 handguns and magnums (Handgun00), 1 the SMGs (Machinegun00), 2 the assault rifles (Machinegun20),
// 3 the long pumps (Shotgun00), 4 the short ones (Shotgun10), 5 RE9's axes (Axe00); -1 none (knives, scoped rifles, launchers...).
int AimFamily(uint16_t item) {
    switch (item) {
    case 0x0102: case 0x0110: case 0x0111: case 0x011E: case 0x011F: case 0x0129: case 0x0112:
    case 0x010B: case 0x011A: case 0x011B:
        return 0;
    case 0x0103: case 0x0113:
        return 1;
    case 0x0109: case 0x011D:
        return 2;
    case 0x0104: case 0x0116:
        return 3;
    case 0x0117: case 0x0119:
        return 4;
    case 0x0118: case 0x0128:
        return NewWeaponAxes() ? 5 : -1;
    default:
        return -1;
    }
}
bool FirearmAim(uint32_t action) { return action >= 0x1B && action <= 0x1E; }
// A gun aimed: the aim (start 0x1B, aim 0x1C, end 0x1D, fire 0x1E) or the sheath's knife aim with a gun in it (draw 0x22, aim 0x23, its
// shot 0x27; user, 2026-11-28: "the quick shot must work from the sheath too").
bool GunAimAction(uint32_t action) { return FirearmAim(action) || action == 0x22 || action == 0x23 || action == 0x27; }
bool PumpGun(uint16_t item) { return item == 0x0104 || item == 0x0116 || item == 0x0117 || item == 0x0119; }  // worked between shots
// The axe in the knife aim (draw 0x22, hold 0x23, attack 0x27) or as the weapon in hand (aim 0x1B / 0x1C, its blow 0x1E).
bool AxeGuardAction(uint32_t action) { return action == 0x22 || action == 0x23 || action == 0x1B || action == 0x1C; }
bool AxeStrikeAction(uint32_t action) { return action == 0x27 || action == 0x1E; }
bool AxeHoldAction(uint32_t action) { return action == 0x23 || action == 0x1C; }

// Player 1 aims a firearm of a family (the game thread's checks).
bool CloseAimAiming(uintptr_t p) {
    uint32_t action = 0;
    if (!p || !actors::OnFoot(p) || !mem::Read(p + 0x10E0, action) || !GunAimAction(action) || PlayerInWeskerMove(p) || DualIdleMotion() ||
        Re6OnGround())
        return false;
    const int family = AimFamily(PlayerHeldItem(p));
    return family >= 0 && family <= 4;
}

// The actions where a posture holds these layers (the game's requests there made ours): a firearm's aim, its end (layer 0 only: the game
// empties layers 1 / 2 there and a pitched copy set there kept a new layer's weight 1 - MODLOG, the aim's end "aiming up for a second"),
// its shots but a pump's or a bolt's (worked between shots, as on RE6's ground); the axe's knife aim and blow (its legs in the holds only).
bool PostureAction(int active, uintptr_t p, uint32_t layer, uint32_t action) {
    if (active == 2) return layer <= 2 ? AxeGuardAction(action) || AxeStrikeAction(action) : AxeHoldAction(action) || AxeStrikeAction(action);
    if (layer > 2)  // a lean's legs (Leon's stance), in the aim's end too (user, 2026-11-30: "the leans still have broken legs": in 0x1D the
                    // game empties layers 3-5, the lean's end on layer 0 has no legs - nothing moved them for its 63-150 frames)
        return g_postureLean.load(std::memory_order_relaxed) &&
               (action == 0x1B || action == 0x1C || action == 0x1D || action == 0x1E || action == 0x23);
    if (action == 0x1B && g_postureQuick.load(std::memory_order_relaxed)) return false;
    if (action == 0x1D) return layer == 0;
    // A pump's or a bolt's shot is the game's (worked between shots), but in the quick shot's posture (user, 2026-11-28: "no quick shot with
    // the M3": its shot and pump the game's, the aim let go at once - the posture never showed).
    // The sheath's shot 0x27 always the game's (user, 2026-11-28: "from the sheath the magazine empties in one shot": the knife aim's shot
    // ends with its motion on layer 0 - our looping posture there kept it firing).
    if (action == 0x27) return false;
    if (action == 0x1E)
        return !PumpGun(PlayerHeldItem(p)) || g_postureQuick.load(std::memory_order_relaxed) || g_postureDraw.load(std::memory_order_relaxed);
    return action == 0x1B || action == 0x1C || action == 0x23;  // (the sheath's draw 0x22 stays the game's: the gun taken from the back)
}

bool EmptyMotion(uint32_t motion) { return (motion & 0xFFFF) == 0xFFFF; }

// The posture's phase (1 start, 2 loop, 3 end) on the layers: false when its list could not be put in player 1's lists.
bool SetPosturePhase(uintptr_t p, int family, Posture posture, int phase, float blend) {
    const bool fp = PostureHasFirstPerson(posture) && FirstPersonOn();
    // The combo's attacks are its list's phases (its loop phase kept for the bookkeeping).
    const int slots = posture == Posture::AxeCombo ? g_comboIndex + 1 : phase;
    // A two-handed gun's lean (user, 2026-11-28: "RE9's left lean with a two-handed gun swaps the hands, Chris kept the gun in the right one"):
    // the gun in the lean's side hand, RE9's right lean played as it is for the right one, mirrored by the game for the left (the gun in the
    // left hand as a left-handed player holds it; the right lean's grip is RE5's, mended by tools/re9_aim_grip.py).
    const bool lean = posture == Posture::LeanRight || posture == Posture::LeanLeft;
    const bool handSwap = lean && family >= 1 && family <= 4;
    const int hand = handSwap ? (posture == Posture::LeanLeft ? 1 : 0) : -1;
    const int list = handSwap ? PostureList(Posture::LeanRight, false) : PostureList(posture, fp);
    uint32_t upper[3]{};
    for (int k = 0; k < 3; ++k)
        if (!(upper[k] = Re9PostureMotion(family, list, static_cast<uint16_t>(3 * (slots - 1) + k)))) return false;
    const bool withLegs = posture == Posture::AxeGuard || posture == Posture::AxeStrike || posture == Posture::AxeCombo || lean;
    const uint32_t legs = withLegs ? Re9PostureMotion(family, list, static_cast<uint16_t>(9 + slots - 1)) : 0;
    if (!EnsureSetMotionHook()) return false;
    TemporaryHand(hand);  // (-1: his own hand back after a two-handed lean)
    if (!g_closePhase) {  // the game's own there, to give back
        for (uint32_t n = 0; n < 6; ++n) {
            uint16_t motion = 0xFFFF, mode = 0;
            mem::Read(LayerRecord(p, n) + 4, motion);
            mem::Read(LayerRecord(p, n) + 0xA, mode);
            g_gameLayer[n] = motion;
            g_gameMode[n] = mode;
        }
    }
    for (int k = 0; k < 3; ++k) g_postureUpper[k] = upper[k];
    g_postureLegs = legs;
    g_postureQuick = posture == Posture::Quick;
    g_postureStrike = posture == Posture::AxeStrike || posture == Posture::AxeCombo;
    g_postureLean = lean;
    g_postureDraw = posture == Posture::Draw || posture == Posture::DrawClose;
    g_postureActive = family == 5 ? 2 : 1;
    uint32_t action = 0;
    mem::Read(p + 0x10E0, action);
    for (uint32_t n = 0; n < 6; ++n) {
        const uint32_t motion = n < 3 ? upper[n] : legs;
        if (!motion || !PostureAction(g_postureActive, p, n, action)) continue;
        const uintptr_t record = LayerRecord(p, n);
        uint16_t current = 0xFFFF, mode = 0;
        mem::Read(record + 4, current);
        mem::Read(record + 0xA, mode);
        if (n >= 1 && n <= 2 && current == 0xFFFF) continue;  // an emptied pitch layer stays empty (see PostureAction)
        SetMotion(p, n, motion, blend, mode, 0.0f);
    }
    g_closePhase = phase;
    g_posture = posture;
    g_postureFamily = family;
    g_postureFp = fp;
    return true;
}

// Research (user, 2026-11-29: "leaving the close aim the legs jump and the camera stays locked a few seconds"): player 1's eight layers
// (motion, weight +0x14, frame +0x18, speed +0x24) every 100 ms over the 2 s after a posture's end, for its first ten ends.
DWORD g_postureEndWatch = 0;
void TickPostureEndWatch(uintptr_t p) {
    static int ends = 0, lines = 0;
    static DWORD seen = 0, last = 0;
    const DWORD now = GetTickCount();
    if (!g_postureEndWatch || !p || ends > 10) return;
    if (g_postureEndWatch != seen) seen = g_postureEndWatch, ++ends, lines = 0, last = 0;
    if (now - g_postureEndWatch > 2000) {
        g_postureEndWatch = 0;
        return;
    }
    if (now - last < 100 || lines >= 20) return;
    last = now;
    ++lines;
    uint32_t action = 0;
    mem::Read(p + 0x10E0, action);
    char text[600];
    int at = std::snprintf(text, sizeof(text), "posture end research: +%u ms action %X", now - g_postureEndWatch, action);
    for (uint32_t layer = 0; layer < 8 && at > 0 && at < static_cast<int>(sizeof(text)); ++layer) {
        const uintptr_t r = LayerRecord(p, layer);
        uint16_t m = 0;
        float w = 0.0f, f = 0.0f, sp = 0.0f;
        mem::Read(r + 4, m), mem::Read(r + 0x14, w), mem::Read(r + 0x18, f), mem::Read(r + 0x24, sp);
        at += std::snprintf(text + at, sizeof(text) - at, " %u:%04X w%.2f f%.0f s%.2f", layer, m, w, f, sp);
    }
    LOG("%s", text);
}

// The game's motions back where ours still are (the game's own requests already there are left: a reload, a weapon change...).
void ReleasePosture(uintptr_t p, const char* why) {
    if (!g_closePhase) return;
    g_postureActive = 0;
    TemporaryHand(-1);
    uint32_t action = 0;
    if (p) mem::Read(p + 0x10E0, action);
    const bool aimLegs = action == 0x1B || action == 0x1C || action == 0x1E || action == 0x23;
    for (uint32_t n = 0; p && n < 6; ++n) {
        const uint32_t ours = n < 3 ? g_postureUpper[n].load() : g_postureLegs.load();
        uint16_t current = 0;
        const uint32_t game = g_gameLayer[n].load();
        if (!ours || !mem::Read(LayerRecord(p, n) + 4, current) || current != (ours & 0xFFFF) || EmptyMotion(game)) continue;
        // A lean's legs at its end (0x1D) or after it: the game's aim legs do not belong there (it empties those layers at its next action).
        if (n >= 3 && !aimLegs) continue;
        // The game's motion given back at the frame its legs' fill has reached (user, 2026-11-30: "leaving the close aim the legs jump": the
        // game's aim end 0x518 given back from its start put his legs back in the aim's stance for a frame - the fill held its last one).
        float start = 0.0f;
        const uint32_t fill = g_postureLegFill.load();
        uint16_t legs = 0;
        if (n == 0 && fill && (fill & 0xFFFF) == (game & 0xFFFF) && mem::Read(LayerRecord(p, 3) + 4, legs) && legs == (fill & 0xFFFF))
            mem::Read(LayerRecord(p, 3) + 0x18, start);
        SetMotion(p, n, game, 8.0f, g_gameMode[n].load(), start);
    }
    g_postureEndWatch = GetTickCount() | 1;  // research: the layers after it (TickPostureEndWatch)
    for (auto& upper : g_postureUpper) upper = 0;
    g_postureLegs = 0;
    // The legs' fill no longer played (user, 2026-11-29: "leaving the close aim the legs jolt": the game's raise stayed on layer 3, its
    // last frame holding the legs - out of the aim the game leaves that layer alone): its weight to 0 over 0.4 s (TickLegFillFade; at once
    // it snapped the legs - the game's next motion on layer 0 blends in from our upper-body-only pose, whose legs are nobody's).
    const uint32_t fill = g_postureLegFill.load();
    if (fill && p && std::strcmp(why, "unload") != 0) {
        g_fillFadeStart = GetTickCount() | 1;
    } else if (g_postureLegFill.exchange(0) && p) {
        uint16_t legs = 0;
        if (mem::Read(LayerRecord(p, 3) + 4, legs) && legs == (fill & 0xFFFF)) mem::Write(LayerRecord(p, 3) + 0x14, 0.0f);
        g_fillFadeStart = 0;
    }
    g_postureLean = false;
    g_postureDraw = false;
    SetRe9AxeArmed(0);
    LOG("RE9 posture: %s off (%s)", PostureName(g_posture), why);
    g_closePhase = 0;
    g_posture = Posture::None;
}

// The posture wanted now: the axe's guard / strike with an RE9 axe; with a firearm the draw (the first aim after a struggle), the quick
// shot's, the close one (an enemy near), a lean (a wall ahead with room on a side: always), the close one again for a wall in front. Never
// RE9's wall posture (user, 2026-11-28: "near, it played the gun raised so as not to shoot; I want the one where Leon pulls his gun back to
// shoot close - RE5 blocks nothing by the distance"). The aim's end: none (its end plays).
Posture WantedPosture(int family, uint32_t action, DWORD now) {
    if (family == 5) {
        if (AxeStrikeAction(action)) return g_axeHeavy ? Posture::AxeStrike : Posture::AxeCombo;
        if (AxeGuardAction(action)) return Posture::AxeGuard;
        return Posture::None;
    }
    if (family < 0 || !GunAimAction(action) || action == 0x1D) return Posture::None;
    const bool fresh = now - g_closeNearSeen.load(std::memory_order_relaxed) < 500;
    const bool enemy = fresh && g_closeNear.load(std::memory_order_relaxed), wall = fresh && g_wallAhead.load(std::memory_order_relaxed);
    const bool wallClose = fresh && g_wallClose.load(std::memory_order_relaxed);
    if (g_drawThisAim) return enemy || wallClose ? Posture::DrawClose : Posture::Draw;
    if (g_re9QuickShotOn.load(std::memory_order_relaxed) && static_cast<int32_t>(g_quickUntil - now) > 0) return Posture::Quick;
    // A lean begun stays while its wall is ahead of where he stood (user, 2026-11-28: "the lean fights with the close aim and they
    // alternate": its step took him past the wall, the probe lost it, the lean ended, he stepped back...): neither the close aim nor the
    // other side take it over.
    if ((g_posture == Posture::LeanLeft || g_posture == Posture::LeanRight) && g_closePhase && g_closePhase != 3 && wall) return g_posture;
    if (g_closeAimOn.load(std::memory_order_relaxed) && enemy) return Posture::Close;
    if (wall && g_roomRight.load(std::memory_order_relaxed)) return Posture::LeanRight;
    if (wall && g_roomLeft.load(std::memory_order_relaxed)) return Posture::LeanLeft;
    if (g_closeAimOn.load(std::memory_order_relaxed) && wallClose) return Posture::Close;
    return Posture::None;
}

// A lean's step aside (user, 2026-11-28: "Chris tries to lean but does not really move aside to clear the wall"; RE9's own lean moves Leon
// 12 cm right or 0-4 cm left, its body leaning out does the rest - too little for RE5's walls): 35 cm towards the open side over the lean's
// start, given back over its end, or at 150 cm a second once the lean is left otherwise; the game's collision after each step.
void TickLeanShift(uintptr_t p) {
    const DWORD now = GetTickCount();
    const float dt = g_leanTick ? std::min(0.1f, static_cast<float>(now - g_leanTick) / 1000.0f) : 0.0f;
    g_leanTick = now;
    float target = 0.0f;
    if (g_closePhase && (g_posture == Posture::LeanRight || g_posture == Posture::LeanLeft)) {
        float frame = 0.0f, length = 0.0f;
        uint16_t current = 0;
        const uintptr_t record = LayerRecord(p, 0);
        mem::Read(record + 4, current);
        mem::Read(record + 0x18, frame);
        mem::Read(record + 0x1C, length);
        float s = 1.0f;
        if (current == (g_postureUpper[0].load() & 0xFFFF) && length > 1.0f && g_closePhase != 2) {
            const float u = std::clamp(frame / (length - 1.0f), 0.0f, 1.0f), eased = u * u * (3.0f - 2.0f * u);
            s = g_closePhase == 1 ? eased : 1.0f - eased;
        }
        constexpr float kLeanStep = 35.0f;
        target = (g_posture == Posture::LeanLeft ? kLeanStep : -kLeanStep) * s;
    }
    float delta = target - g_leanApplied;
    if (!g_closePhase || !(g_posture == Posture::LeanRight || g_posture == Posture::LeanLeft)) {
        const float most = 150.0f * dt;
        delta = std::clamp(delta, -most, most);
    }
    if (std::fabs(delta) < 0.01f) return;
    float at[3]{};
    if (!mem::SafeRead(reinterpret_cast<void*>(p + 0x30), at, sizeof(at))) return;
    const float yaw = QuatYaw(p);
    at[0] += delta * std::cos(yaw);  // his left: the skeleton's +x
    at[2] -= delta * std::sin(yaw);
    mem::SafeWrite(reinterpret_cast<void*>(p + 0x30), at, sizeof(at));
    g_leanApplied += delta;
    g_leanOffset = g_leanApplied;
}

// Render thread, every frame: the aim's bookkeeping (its start, the draw after a struggle, RE9's quick shot) and the posture's phases (start
// -> loop; another posture -> its start; nothing left while aiming -> the game's aim back, blended; the aim let go -> the posture's end).
void TickCloseAim() {
    const uintptr_t p = actors::InGame() ? actors::Player(0) : 0;
    uint32_t action = 0;
    // The axe's blade armed only in its pierce, cleared every other frame (user, 2026-11-28: "from the sheath it now empties the whole
    // magazine": a pierce cut short left the sheath's unit armed - the same unit then held the VZ61, the knife flag test answered "attacking"
    // and its knife-aim shot never stopped).
    if (g_posture != Posture::AxeStrike) SetRe9AxeArmed(0);
    if (!p || !actors::OnFoot(p) || !mem::Read(p + 0x10E0, action)) {
        if (g_closePhase) ReleasePosture(p, "no player on foot");
        TickLegFillFade(p);
        g_wasAiming = false;
        g_leanApplied = 0.0f;  // (nothing given back: no player there to move)
        g_leanOffset = 0.0f;
        return;
    }
    TickLeanShift(p);
    TickPostureEndWatch(p);
    TickLegFillFade(p);
    const DWORD now = GetTickCount();
    const int family = PlayerInWeskerMove(p) || DualIdleMotion() || Re6OnGround() ? -1 : AimFamily(PlayerHeldItem(p));
    const bool aiming = family >= 0 && family <= 4 && GunAimAction(action);
    // The draw after a struggle (user, 2026-11-28: "be more lenient on the window to aim after the escape: sometimes it does not start"):
    // the first aim within 30 s of the grab's end; the end is seen late (the enemy's holding action outlives the grab - logged 80 ms after
    // the aim's start): one seen within 0.8 s of the aim's start draws that aim, one seen within 1.5 s of an aim that drew is not kept for
    // the next aim.
    constexpr DWORD kDrawWindow = 5000;  // (user, 2026-11-29: 30 s "too long" - "5 s please")
    const bool drawOn = g_drawAfterStruggleOn.load(std::memory_order_relaxed);
    if (aiming && !g_wasAiming) {
        g_aimStartTick = now;
        const DWORD ended = g_struggleEnded.load(std::memory_order_relaxed);
        g_drawThisAim = drawOn && ended && now - ended < kDrawWindow;
        if (g_drawThisAim) {
            g_struggleEnded = 0;
            g_drawUntil = now + 4000;
            LOG("RE9 posture: the first aim after a struggle: the draw");
        }
    } else if (aiming && drawOn) {
        const DWORD ended = g_struggleEnded.load(std::memory_order_relaxed);
        if (ended && static_cast<int32_t>(ended - g_aimStartTick) >= 0) {
            if (!g_drawThisAim && ended - g_aimStartTick < 800) {
                g_drawThisAim = true;
                g_drawUntil = now + 4000;
                LOG("RE9 posture: the grab's end seen %u ms into the aim: the draw", ended - g_aimStartTick);
            }
            if (ended - g_aimStartTick < 1500) g_struggleEnded = 0;  // this aim's struggle, not the next one's
        }
    } else if (!aiming && g_wasAiming) {
        g_drawThisAim = false;
        g_quickUntil = 0;
    }
    g_wasAiming = aiming;
    // The draw's one-handed aim held 4 s after its start or its last shot, then the normal aim (user, 2026-11-28: "aiming after a draw,
    // 4 s later it must come back to the normal aim").
    if (g_drawThisAim && aiming && static_cast<int32_t>(now - g_drawUntil) > 0 && g_closePhase != 1 && g_closePhase != 4) {
        g_drawThisAim = false;
        LOG("RE9 posture: the draw's 4 s over: the normal aim");
    }
    // A lean towards the side the camera is not on (the shoulder of his own hand, "Main inversée" included - not P+0x1AF9: a two-handed
    // lean has put the gun in the lean's hand already, user 2026-11-28: "the camera no longer changes for the left leans") puts the camera on
    // that shoulder until the aim ends (user: "so that Chris does not leave the screen"; kept through the aim, no back and forth).
    {
        static int side = 0;
        const int hand = Player1OwnHand();
        if (!aiming) side = 0;
        else if (g_closePhase && g_posture == Posture::LeanLeft && hand != 1) side = 1;
        else if (g_closePhase && g_posture == Posture::LeanRight && hand == 1) side = 2;
        LeanShoulder(side);
    }
    // RE9's quick shot (user, 2026-11-28: "a different posture when you shoot fast, it stays while you keep shooting, back to the normal
    // aim after more than 4 s without a shot"): started by quick_knife.cpp (a shot asked in the aim's raise), each shot in it keeps it 4 s.
    if (g_re9QuickShotOn.load(std::memory_order_relaxed) && aiming) {
        const DWORD asked = g_quickAsked.exchange(0);
        if (asked && now - asked < 1000) g_quickUntil = now + 4000;
        const DWORD shot = g_lastPlayerShot.load(std::memory_order_relaxed);
        if (shot && shot != g_shotSeen) {
            g_shotSeen = shot;
            if (static_cast<int32_t>(g_quickUntil - shot) > 0) g_quickUntil = shot + 4000;
        }
    }
    if (!AxeStrikeAction(action)) g_axeHeavy = false;
    // The axe's attack held 0.2 s from its start without a let-go: the heavy pierce (user, 2026-11-28: "clicking several times it thinks I
    // hold": the second click, 0.2 s on, was taken for a hold - now a release since the attack's start makes it a click).
    if (g_posture == Posture::AxeCombo && !Player1AttackHeld()) g_attackReleased = true;
    if (g_posture == Posture::AxeCombo && !g_axeHeavy && !g_attackReleased && now - g_attackStart > 200) {
        g_axeHeavy = true;
        LOG("RE9 axe: the attack held - the heavy pierce");
    }
    Posture want = WantedPosture(family, action, now);
    if (want == Posture::AxeCombo && g_posture != Posture::AxeCombo) {
        g_comboIndex = g_comboEndedAt && now - g_comboEndedAt < 700 ? (g_comboIndex + 1) % 3 : 0;
        g_attackStart = now;
        g_attackReleased = false;
        g_comboEndedAt = 0;
    }
    // A posture held at least 0.4 s before another one (its start not cut at once by a probe flickering at a distance's edge); the aim's
    // end and nothing to keep it go through.
    constexpr DWORD kPostureDwell = 400;
    if (g_closePhase && family != 5 && want != g_posture && want != Posture::None && now - g_postureSince < kPostureDwell) want = g_posture;  // (not the axe's: its heavy pierce comes at 0.2 s)
    if (g_closePhase && family != g_postureFamily) ReleasePosture(p, "another weapon");
    const uintptr_t record = LayerRecord(p, 0);
    if (want != g_posture && !(g_closePhase == 3 && want == Posture::None)) {
        if (want == Posture::None) {
            const bool aimEnded = action == 0x1D;
            if (g_closePhase && aimEnded && PostureHasEnd(g_posture)) {  // the aim let go: RE9's own end of that posture (layer 0)
                if (!SetPosturePhase(p, g_postureFamily, g_posture, 3, 4.0f)) ReleasePosture(p, "its end not there");
            } else {
                ReleasePosture(p, aimEnded ? "aim let go" : "nothing for it any more");
            }
        } else {
            // From the strike back to the guard: its loop (the guard's start is the axe's draw).
            const bool drawSwap = (want == Posture::Draw && g_posture == Posture::DrawClose) || (want == Posture::DrawClose && g_posture == Posture::Draw);
            const bool toLoop = !PostureHasStart(want) || ((want == Posture::AxeGuard) &&
                                                           (g_posture == Posture::AxeStrike || g_posture == Posture::AxeCombo)) || drawSwap;
            const int phase = g_closePhase;
            const Posture was = g_posture;
            if (SetPosturePhase(p, family, want, toLoop ? 2 : 1, drawSwap ? 10.0f : phase ? 6.0f : 5.0f)) {
                g_postureSince = now;
                if (!phase) LOG("RE9 posture: %s on (item %04X, family %d, action %X)", PostureName(want), PlayerHeldItem(p), family, action);
                else LOG("RE9 posture: %s -> %s", PostureName(was), PostureName(want));
                if (want == Posture::AxeStrike) g_strikeSince = now, g_strikeRecovered = false;
                if (want == Posture::AxeCombo) LOG("RE9 axe: quick attack %d", g_comboIndex + 1);
            } else {
                static DWORD warned = 0;
                if (now - warned > 5000) {
                    warned = now;
                    LOG("RE9 posture: %s refused (its motions not in player 1's lists)", PostureName(want));
                }
            }
        }
        return;
    }
    if (!g_closePhase) return;
    // A shot in the draw (user, 2026-11-28: "a shot in the draw plays RE5's own shot, no transition, not pretty"): RE9's draw's own shot
    // (verD 1100_Shoot, near an enemy 0192_Shoot_Short - phase 4), then its loop again.
    {
        static DWORD seenShot = 0;
        const DWORD shot = g_lastPlayerShot.load(std::memory_order_relaxed);
        if ((g_posture == Posture::Draw || g_posture == Posture::DrawClose) && g_closePhase != 3 && shot != seenShot && now - shot < 300) {
            seenShot = shot;
            // Its loop held (user, 2026-11-28: "the hand goes anywhere at the shot": RE9's shots are additive, on its layer 8 - played as
            // whole poses they threw the arm about); the shot keeps the draw 4 s more.
            g_drawUntil = now + 4000;
            LOG("RE9 posture: %s, a shot (its loop held)", PostureName(g_posture));
        }
        if (shot != seenShot && now - shot >= 300) seenShot = shot;
    }
    // The first person begun or ended in a posture that has its own (the aim's first person comes a frame after the aim): its motions taken.
    if (PostureHasFirstPerson(g_posture) && FirstPersonOn() != g_postureFp && g_closePhase != 3) {
        LOG("RE9 posture: %s, the %s person's motions", PostureName(g_posture), FirstPersonOn() ? "first" : "third");
        SetPosturePhase(p, g_postureFamily, g_posture, g_closePhase == 1 && g_posture != Posture::AxeStrike ? 2 : g_closePhase, 6.0f);
        return;
    }
    uint16_t current = 0;
    float frame = 0.0f, length = 0.0f;
    mem::Read(record + 4, current);
    mem::Read(record + 0x18, frame);
    mem::Read(record + 0x1C, length);
    const uint32_t ours = g_postureUpper[0].load();
    if (current != (ours & 0xFFFF)) {
        // The game's own there in an action the posture does not hold (a pump's shot, a reload, the put-away): left to it; given back to
        // ours when the hook makes its next request ours (the aim again), else the posture ends with the action.
        if (!PostureAction(g_postureActive.load(), p, 0, action)) {
            if (!GunAimAction(action) && !AxeGuardAction(action) && !AxeStrikeAction(action)) ReleasePosture(p, "the game's action");
            return;
        }
        static DWORD put = 0;
        if (now - put > 2000) {
            put = now;
            LOG("RE9 posture: layer 0 had the game's %X in action %X: ours set again", current, action);
        }
        SetPosturePhase(p, g_postureFamily, g_posture, g_closePhase, 4.0f);
        return;
    }
    // The legs while the game's action animates the whole body on layer 0 alone (user, 2026-11-29: "Leon's legs go wild in the close aim, the
    // quick shot, the leans and when the aim is let go"; logged: in the aim's raise 0x1B and its end 0x1D the game leaves layers 3-5 empty and
    // our upper body on layer 0 left the legs with no motion): the game's own layer 0 motion on leg layer 3, in the mode the aim's leg layers
    // last had (its legs only), at our frame (the hook gave ours the game's start).
    {
        static uint32_t legsMode = 0xFFFFFFFF;
        uint16_t legs[3] = { 0xFFFF, 0xFFFF, 0xFFFF };
        for (uint32_t n = 0; n < 3; ++n) mem::Read(LayerRecord(p, 3 + n) + 4, legs[n]);
        const uint32_t game = g_gameLayer[0].load();
        const uint32_t fill = g_postureLegFill.load();
        const bool ourFill = fill && legs[0] == (fill & 0xFFFF);  // (not the game's aim legs: its mode is not theirs)
        if (ourFill && g_fillFadeStart) {  // a posture again while it faded out: kept
            g_fillFadeStart = 0;
            mem::Write(LayerRecord(p, 3) + 0x14, 1.0f);
        }
        if (ourFill) HoldLegFill(p);
        if (!EmptyMotion(legs[0]) && !ourFill && legs[0] != (game & 0xFFFF)) {
            uint16_t mode = 0;
            if (mem::Read(LayerRecord(p, 3) + 0xA, mode)) legsMode = mode;  // the game's own aim legs there
        } else if (!g_postureLegs.load() && legsMode != 0xFFFFFFFF && (EmptyMotion(legs[0]) || (ourFill && (fill & 0xFFFF) != (game & 0xFFFF))) &&
                   EmptyMotion(legs[1]) && EmptyMotion(legs[2]) && !EmptyMotion(game) && (game & 0xFFFF) != (ours & 0xFFFF)) {
            // Only with the layer setup hooked (the legs kept to themselves at once): without it the game's raise would cover the upper body.
            // (Again when the game's motion there changed: its raise 0x1B, then its end 0x1D.)
            if (EnsureLayerSetupHook()) {
                g_postureLegFill = game;
                SetMotion(p, 3, game, 6.0f, legsMode, frame);
                MaskPostureLegFill(p);  // (set up already: the next setup masks it again)
            }
            static DWORD told = 0;
            if (now - told > 2000) {
                told = now;
                LOG("RE9 posture: %s, the legs given the game's %X on layer 3 (action %X, mode %X)", PostureName(g_posture), game & 0xFFFF, action,
                    legsMode);
            }
        }
    }
    // Research (2026-11-28, "the quick shot aims down, locked"): the aim's pitch (P+0x2908, > 0 down; P+0x2A20) and the layers' motions and
    // weights, every 6 frames over the first second of the first postures.
    {
        static int postures = 0, lines = 0;
        static uint32_t seenMotion = 0;
        static DWORD since = 0;
        if (ours != seenMotion) {
            seenMotion = ours;
            ++postures;
            lines = 0;
            since = now;
        }
        if (postures <= 6 && lines < 12 && now - since >= static_cast<DWORD>(lines) * 100u) {
            ++lines;
            float pitch = 0.0f, aimPitch = 0.0f;
            mem::Read(p + 0x2908, pitch);
            mem::Read(p + 0x2A20, aimPitch);
            char text[400];
            int at = std::snprintf(text, sizeof(text), "RE9 posture research: %s action %X pitch %.2f / %.2f, layers", PostureName(g_posture), action,
                                   pitch, aimPitch);
            for (uint32_t layer = 0; layer <= 5 && at > 0 && at < static_cast<int>(sizeof(text)); ++layer) {
                const uintptr_t r = LayerRecord(p, layer);
                uint16_t m = 0;
                float w = 0.0f, f = 0.0f;
                mem::Read(r + 4, m), mem::Read(r + 0x14, w), mem::Read(r + 0x18, f);
                at += std::snprintf(text + at, sizeof(text) - at, " %u:%04X w%.2f f%.0f%s", layer, m, w, f,
                                    layer <= 2 && m == (g_postureUpper[layer].load() & 0xFFFF) ? "*" : "");
            }
            LOG("%s", text);
        }
    }
    // The axe's pierce (75 frames: tools/make_re9_aims.py cuts it, the game's blow ends with it): its blade armed over the thrust (the right
    // hand fastest at frames 33-42), Chris moved along Leon's lunge (its root's travel, ~3 m over frames 0-50: user, 2026-11-28, "Chris stays in
    // place, the attack moves him forward in RE9"), turned by his facing (the motion's x his left, z ahead), the game's collision after.
    if (g_posture == Posture::AxeCombo) {
        static float lastFrame = -1.0f, lastRoot[3]{};
        static int lastIndex = -1;
        static DWORD lastStart = 0;
        if (lastStart != g_attackStart) lastStart = g_attackStart, lastFrame = -1.0f;  // a new attack: the frame before it is not its own
        // The blow's frames (tools/make_re9_aims.py: the right hand's fastest turn - 8 / + 4): third person, first person.
        static constexpr float kBlow[2][3][2] = { { { 13, 25 }, { 6, 18 }, { 13, 25 } }, { { 0, 11 }, { 9, 21 }, { 14, 26 } } };
        if (lastIndex != g_comboIndex) lastIndex = g_comboIndex, lastFrame = -1.0f;
        if (lastFrame >= 0.0f && frame + 5.0f < lastFrame) {  // the game asked the attack again at its end (a click during it): the next one
            g_comboIndex = (g_comboIndex + 1) % 3;
            lastIndex = g_comboIndex;
            lastFrame = -1.0f;
            g_attackStart = now;
            lastStart = now;
            g_attackReleased = false;
            g_comboEndedAt = 0;
            SetPosturePhase(p, g_postureFamily, Posture::AxeCombo, 2, 2.0f);
            LOG("RE9 axe: quick attack %d (chained)", g_comboIndex + 1);
            return;
        }
        const float* blow = kBlow[g_postureFp ? 1 : 0][g_comboIndex];
        uintptr_t knife = 0;
        mem::Read(p + 0x2634, knife);
        SetRe9AxeArmed(frame >= blow[0] && frame <= blow[1] ? knife : 0);
        float rootNow[3]{};
        if (Re9PostureRootAt(family, PostureList(Posture::AxeCombo, g_postureFp), static_cast<uint16_t>(12 + g_comboIndex), frame, rootNow)) {
            if (lastFrame >= 0.0f && frame >= lastFrame && frame - lastFrame < 10.0f) {
                const float dx = rootNow[0] - lastRoot[0], dz = rootNow[2] - lastRoot[2], yaw = QuatYaw(p);
                float at[3]{};
                if (mem::SafeRead(reinterpret_cast<void*>(p + 0x30), at, sizeof(at))) {
                    at[0] += dx * std::cos(yaw) + dz * std::sin(yaw);
                    at[2] += -dx * std::sin(yaw) + dz * std::cos(yaw);
                    mem::SafeWrite(reinterpret_cast<void*>(p + 0x30), at, sizeof(at));
                }
            }
            std::memcpy(lastRoot, rootNow, sizeof(lastRoot));
        }
        lastFrame = frame;
        if (length > 1.0f && frame >= length - 1.0f && !g_comboEndedAt) {
            g_comboEndedAt = now ? now : 1;
            SetRe9AxeArmed(0);
        }
        return;
    }
    if (g_posture == Posture::AxeStrike) {
        static float lastFrame = -1.0f, lastRoot[3]{};
        if (lastFrame >= 0.0f && frame + 5.0f < lastFrame) {  // played again from its start (the attack held): a new blow
            g_strikeRecovered = false;
            g_strikeSince = now;
            lastFrame = -1.0f;
            LOG("RE9 posture: the axe's pierce again (the attack held)");
        }
        uintptr_t knife = 0;
        mem::Read(p + 0x2634, knife);
        SetRe9AxeArmed(frame >= 30.0f && frame <= 45.0f ? knife : 0);
        float rootNow[3]{};
        if (Re9PostureRootAt(family, PostureList(Posture::AxeStrike, g_postureFp), 12, frame, rootNow)) {
            if (lastFrame >= 0.0f && frame >= lastFrame && frame - lastFrame < 10.0f && !g_strikeRecovered) {
                const float dx = rootNow[0] - lastRoot[0], dz = rootNow[2] - lastRoot[2], yaw = QuatYaw(p);
                float at[3]{};
                if (mem::SafeRead(reinterpret_cast<void*>(p + 0x30), at, sizeof(at))) {
                    at[0] += dx * std::cos(yaw) + dz * std::sin(yaw);
                    at[2] += -dx * std::sin(yaw) + dz * std::cos(yaw);
                    mem::SafeWrite(reinterpret_cast<void*>(p + 0x30), at, sizeof(at));
                }
            }
            std::memcpy(lastRoot, rootNow, sizeof(lastRoot));
        }
        lastFrame = frame;
        if (length > 1.0f && frame >= length - 1.0f && !g_strikeRecovered) {
            g_strikeRecovered = true;
            SetRe9AxeArmed(0);
            LOG("RE9 posture: the axe's pierce played (%u ms, action %X)", now - g_strikeSince, action);
        }
        return;
    }
    // The end's slow settle hurried (user, 2026-11-30: "leaving the close aim the camera stays locked a few seconds"): the game's aim end
    // 0x1D lasts as long as layer 0's motion and turns nothing by the mouse - RE9's ends are 63-150 frames (the game's own 30), their gun down
    // by about a third of them, the rest a slow settle of 3-26 degrees: from there played in 12 frames.
    if (g_closePhase == 3) {
        const float settle = PostureEndSettle(g_postureFamily, g_posture);
        if (settle > 0.0f && length > settle + 13.0f && frame >= settle) {
            const float hurry = std::clamp((length - settle) / 12.0f, 1.0f, 8.0f);
            float speed = 0.0f;
            if (mem::Read(record + 0x24, speed) && speed > 0.0f && speed < hurry - 0.01f) {
                mem::Write(record + 0x24, hurry);
                for (uint32_t n = 3; n < 6; ++n) {  // a lean's legs with it
                    uint16_t legs = 0;
                    const uint32_t ourLegs = g_postureLegs.load();
                    if (ourLegs && mem::Read(LayerRecord(p, n) + 4, legs) && legs == (ourLegs & 0xFFFF)) mem::Write(LayerRecord(p, n) + 0x24, hurry);
                }
                LOG("RE9 posture: %s's end hurried x%.1f from frame %.0f of %.0f", PostureName(g_posture), hurry, frame, length);
            }
        }
    }
    const bool done = length > 1.0f && frame >= length - 1.0f;
    if (!done) return;
    if (g_closePhase == 1 || g_closePhase == 4) {  // its start or the draw's shot played: its loop
        SetPosturePhase(p, g_postureFamily, g_posture, 2, g_closePhase == 4 ? 4.0f : 2.0f);
    } else if (g_closePhase == 3) {
        ReleasePosture(p, "its end played");
    }
}

void TickAimWalk() {
    LARGE_INTEGER now{}, freq{};
    QueryPerformanceCounter(&now);
    QueryPerformanceFrequency(&freq);
    float dt = g_last.QuadPart ? static_cast<float>(now.QuadPart - g_last.QuadPart) / static_cast<float>(freq.QuadPart) : 0.0f;
    g_last = now;
    if (dt > 0.1f) dt = 0.1f;
    dt *= Player1TimeSpeed();  // the game's time speed ("Vitesse du temps", user 2026-10-21)
    const uintptr_t p = actors::Player(0);
    uint32_t action = 0;
    // Not aboard the boat or the truck: his position there is the vehicle's local one.
    if (!actors::InGame() || !p || !actors::OnFoot(p) || !mem::Read(p + 0x10E0, action)) {
        RestoreLegLayer(p);
        g_havePrev = false;
        if (!g_boatCamera) hooks::TakeRawMouseX();  // TickBoatCamera's while driving the airboat
        return;
    }
    TickMouseTurn(p, action);
    TickPadIgnoredTurn(p, action, dt);
    if (LocomotionAction(action)) {  // layer 0's walk / run phase, for the legs taking over at the next action (legStart)
        uint16_t m = 0;
        float frame = 0.0f;
        if (mem::Read(LayerRecord(p, 0) + 4, m) && mem::Read(LayerRecord(p, 0) + 0x18, frame) && ((m & 0xFF) >= 0x01 && (m & 0xFF) <= 0x06)) {
            g_lastLocoPhase.motion = m;
            g_lastLocoPhase.frame = frame;
            g_lastLocoPhase.tick = GetTickCount64();
        }
    }
    if (g_groundLegs) return;  // on the ground (RE6): the leg layer is Re6GroundLegs's, no walking yet
    if (TickLowReady(p, action)) return;  // RE6's handgun low ready over his own legs (the layer is its)
    if (!WalkAction(action, p) || QuickShotHoldsPlayer()) {
        StopWalkVelocity();
        RestoreLegLayer(p);
        return;
    }
    float f = 0.0f, r = 0.0f;  // forward, left
    const uintptr_t input = InputBlock(p);
    float stick[2]{};
    const bool usePad = PadInUse(p);
    if (usePad && PadMouseWayNow()) {  // the game does not see the left stick in this aim: its real position
        float x = 0.0f, y = 0.0f;
        hooks::PadLeftStick(x, y);
        f = y;
        r = -x;
        if (f * f + r * r < 0.25f * 0.25f) f = r = 0.0f;
    } else if (usePad && input && mem::SafeRead(reinterpret_cast<void*>(input + 0x410), stick, sizeof(stick))) {
        f = stick[1];
        r = -stick[0];
        if (f * f + r * r < 0.25f * 0.25f) f = r = 0.0f;  // stick dead zone
    } else {
        const bool forward = GameButtonHeld(0x00, Player1Pad()), back = GameButtonHeld(0x01, Player1Pad());
        const bool left = GameButtonHeld(0x02, Player1Pad()), right = GameButtonHeld(0x03, Player1Pad());
        f = (forward ? 1.0f : 0.0f) - (back ? 1.0f : 0.0f);
        r = (left ? 1.0f : 0.0f) - (right ? 1.0f : 0.0f);
    }
    if (f == 0.0f && r == 0.0f) {
        StopWalkVelocity();
        RestoreLegLayer(p);
        return;
    }
    // The direction in the world: relative to Chris on the keyboard (the mouse turns him, the camera follows), relative
    // to the camera on a pad (the right stick turns the camera around him, user, 2026-10-20: forward went sideways).
    // The leg motion follows the direction relative to Chris. In the RE6 locomotion's kept camera (reload, weapon change,
    // heal) relative to the camera with the keyboard too (user, 2026-10-24: facing the camera, forward walked him back).
    float yaw = 0, pos[3]{};
    yaw = QuatYaw(p);
    if (!mem::SafeRead(reinterpret_cast<void*>(p + 0x30), pos, sizeof(pos))) return;
    float base = yaw;
    if ((usePad || g_locoKeeping) && CameraYaw(base)) base = Wrap(base - ParentYaw(p));  // the camera's, on his platform
    else base = yaw;
    const float len = std::sqrt(f * f + r * r);
    const float mx = (std::sin(base) * f + std::cos(base) * r) / len;  // side (left) = (cos, -sin): user, 2026-10-15
    const float mz = (std::cos(base) * f - std::sin(base) * r) / len;
    // RE6 mode through a reload, weapon change or heal: he turns to his direction at the mode's speed and walks ahead.
    const bool facesWay = g_locoKeeping && MouseIgnored(action) && !KeptStrafes(p, action);
    if (facesWay) {
        const float want = std::atan2(mx, mz), diff = Wrap(want - yaw);
        const float turn = g_locoTurnSpeed.load(std::memory_order_relaxed) * 0.0174533f * dt;
        yaw = std::fabs(diff) <= turn ? want : Wrap(yaw + (diff > 0.0f ? turn : -turn));
        SetBodyYaw(p, yaw);
    }
    float fr = mx * std::sin(yaw) + mz * std::cos(yaw), rr = mx * std::cos(yaw) - mz * std::sin(yaw);
    // Turning to his way there, his legs the forward walk's or run's (user, 2026-11-17: "the legs bug walking or running during a weapon
    // switch and the knife repair" - recorded, research/legs_bug/rec1.txt: the legs picked from the way against his body while he turned
    // went side step, diagonal, walk and run within a turn, each change starting its motion again).
    if (facesWay) fr = 1.0f, rr = 0.0f;
    const bool frontBack = std::fabs(fr) >= 0.5f * std::fabs(rr);  // the dominant axis picks the motion
    // Dying (user, 2026-10-20: aiming walked faster than the dying walk): no run, half the walking speed.
    const bool dying = Player1Dying();
    const bool running = fr > 0.0f && frontBack && !dying && RunAllowed(action);
    // A left-handed player's motions play mirrored (user, 2026-10-26: Sheva's legs walked right-handed under her
    // left-handed aim, her body twisted): the game's layer 0 mode has bit 0x100 then (Sheva 0x140 / 0x141 / 0x144,
    // Chris 0x40 / 0x41 / 0x44; trainer.log SetMotion lines); the legs take it too, a side step mirrored is the other
    // side's.
    uint16_t baseMode = 0;
    mem::Read(LayerRecord(p, 0) + 0xA, baseMode);
    const uint32_t mirror = baseMode & 0x100;
    const bool towardsLeft = mirror ? rr <= 0.0f : rr > 0.0f;
    // The legs walk in the list the aim plays from (user, 2026-10-26: Sheva's body twisted walking forward with her
    // bow): its aim and walk are in bank 2 (0x216 / 0x218 / 0x21A, walk 0x201-0x203: trainer.log), the other weapons'
    // in bank 5, same indices.
    uint16_t baseMotion = 0;
    mem::Read(LayerRecord(p, 0) + 4, baseMotion);
    const uint32_t bank = (baseMotion >> 8) == 2 ? 0x200u : 0x500u;
    uint32_t motion = bank | ((running ? kRun
                               : frontBack ? (fr < 0.0f ? kWalkBack : kWalk) : (towardsLeft ? kWalkLeft : kWalkRight)) & 0xFF);
    // The diagonals (user, 2026-11-13: "the game has none: take RE4's legs for the diagonals, aiming and not"): Leon's standing walks
    // forward-left / back-right and their mirrors (re4r_crouch.lmt 13-16) in the 45-degree sectors between the four ways.
    if (!running && Re4rWalkDiagonalsOn()) {
        const float side = mirror ? -rr : rr;  // + left
        const float angle = std::atan2(side, fr) * 57.2958f;
        const int sector = static_cast<int>(std::floor((angle + 22.5f) / 45.0f)) & 7;
        static constexpr int kDiag[8] = { 0, 13, 0, 16, 0, 14, 0, 15 };
        if (kDiag[sector])
            if (const uint32_t diag = Re4rCrouchMotion(static_cast<uint16_t>(kDiag[sector]), true)) motion = diag;
    }
    float legStart = 0.0f;
    if (!g_moving) {
        uint16_t saved = 0, mode = 0;
        mem::Read(LayerRecord(p, kLegLayer) + 4, saved);
        mem::Read(LayerRecord(p, kLegLayer) + 0xA, mode);
        g_savedMotion = saved;
        g_savedMode = mode;
        g_moving = true;
        // Its step where the walk or run was (user, 2026-11-17: the legs "jumped" at a weapon switch while running - they started their
        // cycle again): the same walk / run of layer 0 within 0.4 s, its frame then (60 a second since).
        const LocoPhase& last = g_lastLocoPhase;
        if (last.motion && (last.motion & 0xFF) == (motion & 0xFF) && GetTickCount64() - last.tick < 400)
            legStart = last.frame + static_cast<float>(GetTickCount64() - last.tick) * 0.06f;
    }
    // The fire action puts its own motion on layer 7 (user, 2026-10-15: the legs froze when shooting): it becomes the
    // motion given back at the end, and the walk goes back on.
    uint16_t current = 0, layerMode = 0;
    mem::Read(LayerRecord(p, kLegLayer) + 4, current);
    if (g_legMotion && current != g_legMotion) {
        mem::Read(LayerRecord(p, kLegLayer) + 0xA, layerMode);
        g_savedMotion = current;
        g_savedMode = layerMode;
        g_legMotion = 0;
    }
    {
        bool empty = true;
        for (int n = 3; n <= 5 && empty; ++n) {
            uint16_t m = 0;
            empty = mem::Read(LayerRecord(p, n) + 4, m) && m == 0xFFFF;
        }
        if (empty != g_walkHips && g_legMotion) {  // set up again (the mask is made at its setup, MaskLegLayer), at its own step
            uint16_t m = 0;
            if (mem::Read(LayerRecord(p, kLegLayer) + 4, m) && m == (g_legMotion & 0xFFFF)) mem::Read(LayerRecord(p, kLegLayer) + 0x18, legStart);
            g_legMotion = 0;
        }
        g_walkHips = empty;
    }
    if (g_legMotion != motion || g_legMirror != mirror) {
        g_legMotion = motion;
        g_legMirror = mirror;
        // At once when it goes on with the walk / run's step (a fade from the action's own standing legs was the jump).
        SetMotion(p, kLegLayer, motion, legStart > 0.0f ? 0.0f : 10.0f, 0x40 | mirror, legStart);
        g_walkLegs = true;
    }
    MaskLegLayer(p);
    // Their step every tick (the game asks its walk at the action's end in its own update, before this thread's next tick: rec2.txt).
    {
        uint16_t legs = 0;
        float legFrame = 0.0f;
        if (mem::Read(LayerRecord(p, kLegLayer) + 4, legs) && legs == (g_legMotion & 0xFFFF) && mem::Read(LayerRecord(p, kLegLayer) + 0x18, legFrame)) {
            g_walkEnd.motion = legs;
            g_walkEnd.frame = legFrame;
            g_walkEnd.tick = GetTickCount64();
        }
    }
    // During the parry's guard player 1's time runs faster (wesker_moves.cpp): the legs keep their pace.
    if (g_nativeWalk.load(std::memory_order_relaxed)) {  // the game moves him by the legs' motion (see g_nativeWalk)
        mem::Write(LayerRecord(p, kLegLayer) + 0x24, WeskerGuardLegSpeed() * (dying ? 0.5f : 1.0f));
        StopWalkVelocity();
        return;
    }
    mem::Write(LayerRecord(p, kLegLayer) + 0x24, WeskerGuardLegSpeed());
    float step = (running ? g_runSpeed : g_speed).load(std::memory_order_relaxed) * dt * std::min(len, 1.0f);
    if (dying) step *= 0.5f;
    // No sprint during actions (user, 2026-10-20): the run speed only.
    if (WalkStepsOnGameThread()) {  // the game's frames move him (AimWalkGameStep)
        const float speed = (running ? g_runSpeed : g_speed).load(std::memory_order_relaxed) * std::min(len, 1.0f) *
                            (dying ? 0.5f : 1.0f) * Player1TimeSpeed();
        g_walkVx = mx * speed;
        g_walkVz = mz * speed;
        g_walkPlayer = p;
        g_walkVelocityTick = GetTickCount64();
        return;
    }
    pos[0] += mx * step;
    pos[2] += mz * step;
    mem::SafeWrite(reinterpret_cast<void*>(p + 0x30), pos, sizeof(pos));
}
}  // namespace

// wesker_moves.cpp: RE6's ground pose while he stays down aiming (user, 2026-11-08): the leg layer plays it on the hips and
// legs, the game's aim keeps the rest (the weapon, the fire, the crosshair).
void Re6GroundLegs(uintptr_t p, uint32_t motion, bool wholeBody, float startFrame, bool ownRoot) {
    if (!p || !motion || !EnsureLayerSetupHook()) return;
    uint16_t current = 0, mode = 0, baseMode = 0;
    const uintptr_t record = LayerRecord(p, kLegLayer);
    mem::Read(record + 4, current);
    if (!g_moving) {
        mem::Read(record + 0xA, mode);
        g_savedMotion = current;
        g_savedMode = mode;
        if (!mem::Read(record + 0x24, g_savedWeight)) g_savedWeight = -1.0f;
        g_moving = true;
    }
    g_groundLegs = true;
    g_upperOverlay = false;  // the low ready's layer becomes the ground's
    g_shotLayer = false;     // and a quick shot's
    g_groundFull = wholeBody;
    g_groundRoot = ownRoot;
    StopWalkVelocity();
    // Also when the motion is already there but not as ours: the SetMotion hook gives the game's own request on this layer the last slide's motion before the first tick,
    // and with g_legMotion unset the layer was never masked: its spine over the aim (30 degrees) and its root moving him (user, 2026-11-08: "twisted one time in two,
    // and those go further"; after a roll the hook gave the ground's motion instead, so the slide was set up here).
    // A left-handed player (user, 2026-11-10: "you forgot to mirror the slide's legs in the left-handed animation"): layer 0's mirror
    // bit was read once, at the slide's start, before the aim (mirrored) began; now his handedness byte P+0x1AF9 (1 left: "Main
    // inversée" or Sheva's own) too, every update, the legs set again when it differs.
    mem::Read(LayerRecord(p, 0) + 0xA, baseMode);
    uint8_t hand = 0;
    mem::Read(p + 0x1AF9, hand);
    const uint32_t mirror = (((baseMode & 0x100) || hand == 1) != g_legFlip.load(std::memory_order_relaxed)) ? 0x100u : 0u;
    uint16_t nowMode = 0;
    mem::Read(record + 0xA, nowMode);  // the layer as it is (a game request may have set its own mode)
    if (current != motion || g_legMotion != motion || mirror != g_legMirror || (nowMode & 0x100u) != mirror) {
        g_legMotion = motion;
        g_legMirror = mirror;
        const float blend = g_nextLegBlend.exchange(0.0f);
        SetMotion(p, kLegLayer, motion, blend > 0.0f ? blend : 4.0f, 0x40 | g_legMirror, startFrame);
        // A long blend (RE4 remake's crouch: user, 2026-11-13, "the fades still do not work"; logged: +0x24 written to 1 every frame here
        // ended it at once) left to run.
        if (blend > 4.0f) g_legBlendHoldUntil = GetTickCount64() + static_cast<ULONGLONG>(blend * 1000.0f / 60.0f);
    }
    MaskLegLayer(p);
    if (GetTickCount64() >= g_legBlendHoldUntil.load(std::memory_order_relaxed)) mem::Write(record + 0x24, 1.0f);
}
// RE6's upper body on the game's three aiming layers (the game blends them by the pitch): put back whenever the game changes them.
// sync: these motions run with the slide's frame; layers 1 and 2 keep the last slide's motion at a stale frame after a tap (only layer 0 is taken by the whole-body
// slide), and the same motion was left alone: the arms stayed aside on the next slide (user, 2026-11-08: "after a click's slide the next one is wrong").
// blend: the frames the game interpolates a changed motion over (the slide's pose turned to the aim: user, 2026-11-09).
void Re6AimLayers(uintptr_t p, const uint32_t (&motions)[3], float startFrame, bool sync, float blend) {
    for (uint32_t n = 0; n < 3; ++n) {
        const uintptr_t record = LayerRecord(p, n);
        uint16_t current = 0, mode = 0;
        mem::Read(record + 4, current);
        float frame = startFrame;
        if (sync) mem::Read(record + 0x18, frame);
        if (!motions[n] || (current == motions[n] && std::fabs(frame - startFrame) < 8.0f)) continue;
        mem::Read(record + 0xA, mode);
        SetMotion(p, n, motions[n], blend, mode, startFrame);
    }
}
bool OwnSetMotionCall() { return g_ownSetMotion > 0; }
// Three consecutive layers from `first` (the knife's Leon slashes on the aim's leg layers 3-5): each set where it is not that motion yet.
void LayersMotions(uintptr_t p, uint32_t first, const uint32_t (&motions)[3], float startFrame, float blend) {
    for (uint32_t n = 0; n < 3; ++n) {
        const uintptr_t record = LayerRecord(p, first + n);
        uint16_t current = 0, mode = 0;
        mem::Read(record + 4, current);
        if (!motions[n] || current == (motions[n] & 0xFFFF)) continue;
        mem::Read(record + 0xA, mode);
        SetMotion(p, first + n, motions[n], blend, mode, startFrame);
    }
}
// swaps.cpp's SetMotion hook (game thread): while the low ready holds the leg layer, the game's own request there is kept to be given
// back at the end and the low ready stays, at its frame (user, 2026-11-10: "the animation fights to go back to the high ready: I
// sometimes see the high one for a frame"; logged: the game puts its own motion there at every action change - wait, walk, run - and
// the tick put the low ready back one frame later, blended).
constexpr uint32_t kKeepLegLayer = 0xFFFFFFFFu;  // swaps.cpp's SetMotion hook: the game's request not made
uint32_t LowReadyLayerMotion(uintptr_t unit, uint32_t layer, uint32_t motion, uint32_t& start, uint32_t& speed, uint32_t& mode) {
    if (layer == kLegLayer && unit && unit == actors::Player(1)) return WalkP2LayerMotion(motion, start, speed, mode);  // player 2's walk
    // The walk during actions too (user, 2026-11-17: "the legs jump" during a weapon switch, the pump's shots and the knife repair - recorded,
    // research/legs_bug/rec1.txt: each shot the game's own 0x17E on the layer for a frame, then the walk set again from its start).
    const bool walk = g_moving && g_walkLegs && !g_groundLegs && !g_upperOverlay && !g_turnSteps;
    const bool ours = (g_upperOverlay && !g_groundLegs) || g_shotLayer || walk;  // the low ready / stamina-out pose, a quick shot, the walk
    if (layer != kLegLayer || !ours || !g_legMotion || unit != actors::Player(0)) return motion;
    if ((motion & 0xFFFF) == (g_legMotion & 0xFFFF)) return motion;  // ours
    g_savedMotion = motion;
    g_savedMode = static_cast<uint16_t>(mode);
    uint16_t current = 0;
    float frame = 0.0f;
    const uintptr_t record = LayerRecord(unit, kLegLayer);
    // Not dropped (tried 2026-11-10: the game's actions wait for their own motion there - its turns 7 / 8 then flipped with the wait every
    // frame and player 1 was stuck, user: "even worse, stuck in the loop"); kKeepLegLayer stays unused. Ours set again a frame on (a
    // request every frame stood it still at the same frame: the shotgun's pump, frame 48 of 119).
    if (mem::Read(record + 4, current) && current == (g_legMotion & 0xFFFF) && mem::Read(record + 0x18, frame)) {
        frame += 1.0f;
        if (g_shotLayer) g_shotLastFrame = frame;
        std::memcpy(&start, &frame, sizeof(start));
    } else if (g_shotLayer) {  // the layer lost it (another way): back from where it was (user, 2026-11-10: "the shotgun looped up to 3 times")
        std::memcpy(&start, &g_shotLastFrame, sizeof(start));
    }
    mode = 0x40 | g_legMirror;
    // At its own speed (user, 2026-11-10: a shotgun quick shot stuck in its shot and pump: the game's own request there carried its speed,
    // a held pose's 0, and the RE6 shot froze in the middle, player 1 held until its end).
    const float one = 1.0f;
    std::memcpy(&speed, &one, sizeof(speed));
    return g_legMotion;
}
// swaps.cpp's SetMotion hook (game thread): the game's own walk / run on layers 0-2 right after the walk during actions' legs were given
// back (user, 2026-11-17: "for the weapon switch it still jumps" - its walk started again at frame 0.8, the legs were at 36): from their
// step (the same kind: walk 0x01-0x03, run 0x04-0x06; 60 frames a second since).
void WalkPhaseStart(uintptr_t unit, uint32_t layer, uint32_t motion, uint32_t& start) {
    if (layer <= 2 && unit && unit == actors::Player(1)) {
        WalkPhaseStartP2(layer, motion, start);
        return;
    }
    if (layer > 2 || unit != actors::Player(0) || !g_walkEnd.motion) return;
    uint32_t action = 0;
    if (!mem::Read(unit + 0x10E0, action) || !LocomotionAction(action)) return;  // back to his walk / run (not the action's own requests)
    const ULONGLONG since = GetTickCount64() - g_walkEnd.tick;
    if (since > 300) {
        g_walkEnd.motion = 0;
        return;
    }
    const auto kind = [](uint32_t m) { const uint32_t s = m & 0xFF; return s >= 1 && s <= 3 ? 1 : s >= 4 && s <= 6 ? 2 : 0; };
    if ((motion & 0xFFFF) == 0xFFFF || !kind(motion) || kind(motion) != kind(g_walkEnd.motion)) return;
    const float frame = g_walkEnd.frame + static_cast<float>(since) * 0.06f;
    std::memcpy(&start, &frame, sizeof(start));
    if (layer == 0) LOG("aim walk: the game's walk %X from the legs' step %.1f", motion, frame);
}

// re6_motions.cpp's "Diagnostic : état des animations du joueur 1": the walk during actions' and the leg layer's state.
void LogWalkState() {
    const uintptr_t p = actors::InGame() ? actors::Player(0) : 0;
    if (!p) return;
    const uintptr_t record = LayerRecord(p, kLegLayer);
    uint32_t motion = 0, action = 0;
    uint16_t mode = 0, flags = 0;
    float weight = 0.0f, frame = 0.0f, speed = 0.0f, forward = 0.0f, left = 0.0f;
    mem::Read(record + 4, motion);
    mem::Read(record + 8, flags);
    mem::Read(record + 0xA, mode);
    mem::Read(record + 0x14, weight);
    mem::Read(record + 0x18, frame);
    mem::Read(record + 0x24, speed);
    mem::Read(p + 0x10E0, action);
    Player1Direction(forward, left);
    LOG("state: action %X, leg layer motion %X flags %X mode %X weight %.2f frame %.1f speed %.2f; moving %d walk legs %d ground legs %d "
        "upper overlay %d leg motion %X mirror %X flip %d; pad in use %d pad %d, held %.2f / %.2f; setup hook %d",
        action, motion & 0xFFFF, flags, mode, weight, frame, speed, g_moving, g_walkLegs, g_groundLegs, g_upperOverlay, g_legMotion & 0xFFFF,
        g_legMirror, g_legFlip.load() ? 1 : 0, PadInUse(p) ? 1 : 0, Player1Pad(), forward, left, g_setupCall && g_setupCall->IsApplied() ? 1 : 0);
}

// wesker_moves.cpp's crawl: the ground's legs mirrored (a left-handed player): his left crawl is the right one's motion.
bool Re6GroundLegsMirrored() { return g_legMirror != 0; }
// The leg layer's motion set again at its own frame at once (wesker_moves.cpp, RE4 remake's crouch: the next change then cross-fades from
// the pose shown - the descent's own start did, the rise without it snapped, user 2026-11-13).
void LegLayerPrime(uintptr_t p) {
    if (!p || !g_groundLegs || !g_legMotion) return;
    const uintptr_t record = LayerRecord(p, kLegLayer);
    float frame = 0.0f;
    mem::Read(record + 0x18, frame);
    SetMotion(p, kLegLayer, g_legMotion, 0.01f, 0x40 | g_legMirror, frame);
}

void Re6GroundLegsOff(uintptr_t p) {
    g_legFlip = false;
    if (!g_groundLegs) return;
    g_groundLegs = false;
    RestoreLegLayer(p);
}
// wesker_moves.cpp's walk diagonals with the low ready (user, 2026-11-14: "sometimes a little jump, one frame of the high pose instead of
// the low one, in the diagonals"): out of a diagonal the leg layer goes straight to the low ready (blended from the diagonal, whose upper
// body is the low ready's), not given back to the game's own motion first and the low ready set again a frame later.
bool Re6GroundLegsToLowReady(uintptr_t p) {
    uint32_t action = 0;
    if (!p || !g_groundLegs || !mem::Read(p + 0x10E0, action)) return false;
    g_groundLegs = false;
    g_legFlip = false;
    if (TickLowReady(p, action)) return true;
    g_groundLegs = true;  // not there: the usual way back (Re6GroundLegsOff)
    return false;
}

// quick_knife.cpp's RE6 quick shots (user, 2026-11-09): RE6's whole-body shot on the leg layer from its frame 0, every joint, its root's
// translation moving him (the shot steps back), its turn none (the shot turns him), mirrored for a left-handed player; kept through
// the game's aim and fire requests there (LowReadyLayerMotion).
bool PlayShotLayer(uintptr_t p, uint32_t motion) {
    if (!p || !motion || !EnsureLayerSetupHook()) return false;
    EnsureSetMotionHook();
    const uintptr_t record = LayerRecord(p, kLegLayer);
    uint16_t current = 0, mode = 0;
    mem::Read(record + 4, current);
    if (!g_moving) {
        mem::Read(record + 0xA, mode);
        g_savedMotion = current;
        g_savedMode = mode;
        g_moving = true;
    }
    g_upperOverlay = false;
    g_groundLegs = true;
    g_groundFull = true;
    g_groundRoot = true;
    g_shotLayer = true;
    g_shotLastFrame = 0.0f;
    StopWalkVelocity();
    uint8_t hand = 0;
    mem::Read(p + 0x1AF9, hand);
    g_legMirror = hand == 1 ? 0x100u : 0u;
    g_legMotion = motion;
    const bool set = SetMotion(p, kLegLayer, motion, 4.0f, 0x40 | g_legMirror, 0.0f);
    MaskLegLayer(p);
    mem::Write(record + 0x24, 1.0f);
    return set;
}

// Its frame and length (-1 when the layer no longer plays it).
float ShotLayerFrame(uintptr_t p) {
    uint16_t current = 0;
    float frame = -1.0f;
    const uintptr_t record = p ? LayerRecord(p, kLegLayer) : 0;
    if (!g_shotLayer || !p || !mem::Read(record + 4, current) || current != (g_legMotion & 0xFFFF) || !mem::Read(record + 0x18, frame))
        return -1.0f;
    g_shotLastFrame = frame;
    return frame;
}

float ShotLayerLength(uintptr_t p) {
    float length = 0.0f;
    return p && mem::Read(LayerRecord(p, kLegLayer) + 0x1C, length) ? length : 0.0f;
}

void StopShotLayer(uintptr_t p) {
    if (!g_shotLayer) return;
    g_shotLayer = false;
    Re6GroundLegsOff(p);
}

// Player 1's pad mask build (game thread, once a game frame, in his update): the aim walk's step (see g_walkVx).
void AimWalkGameStep() {
    uintptr_t clock = 0;
    float dt = 0.0f;  // the game's frame in seconds, before the time speed (in the velocity)
    if (!mem::Read(reinterpret_cast<uintptr_t>(mem::Rva(0xDB209C)), clock) || !clock || !mem::Read(clock + 0x24, dt) ||
        !(dt > 0.0f))
        return;
    dt = std::min(dt, 0.1f);
    g_walkGameStepTick = GetTickCount64();
    const ULONGLONG t = g_walkVelocityTick.load(std::memory_order_relaxed);
    const uintptr_t p = g_walkPlayer.load(std::memory_order_relaxed);
    if (!t || GetTickCount64() - t > 150 || !p || p != actors::Player(0) || dt <= 0.0f) return;
    const float vx = g_walkVx.load(std::memory_order_relaxed), vz = g_walkVz.load(std::memory_order_relaxed);
    if (vx == 0.0f && vz == 0.0f) return;
    float pos[3]{};
    if (!mem::SafeRead(reinterpret_cast<void*>(p + 0x30), pos, sizeof(pos))) return;
    pos[0] += vx * dt;
    pos[2] += vz * dt;
    mem::SafeWrite(reinterpret_cast<void*>(p + 0x30), pos, sizeof(pos));
}

// re6_motions.cpp: player 1 sprinting ("Sprint (tenir la course)").
bool Player1Sprinting() { return g_sprinting; }
bool Player2Sprinting() { return g_p2Run.sprinting; }  // stamina.cpp: player 2's own sprint
// swaps.cpp's slide: the run key really held now (the pad's real bit, else the keyboard / pad button), as the sprint reads it.
bool Player1SprintKeyHeld() {
    const uintptr_t p = actors::InGame() ? actors::Player(0) : 0;
    if (!p) return false;
    return PadInUse(p) ? g_padRunReal.load(std::memory_order_relaxed) : RawButtonHeld(0x04, -1) || RawButtonHeld(0x04, Player1Pad());
}

// The normal camera's eye (+0x170) and its yaw / pitch (up > 0) towards its target (+0x190): [[RVA 0xE3457C]+0x34]+0xDF0
// (uCameraQFPS, also the aim camera: its mode bytes +0x1B1..).
bool CameraRay(float* eye, float& yaw, float& pitch) {
    uintptr_t holder = 0, ctrl = 0, cam = 0;
    float target[3]{};
    if (!mem::Read(reinterpret_cast<uintptr_t>(mem::Rva(0xE3457C)), holder) || !holder ||
        !mem::Read(holder + 0x34, ctrl) || !ctrl || !mem::Read(ctrl + 0xDF0, cam) || !cam ||
        !mem::SafeRead(reinterpret_cast<void*>(cam + 0x170), eye, 3 * sizeof(float)) ||
        !mem::SafeRead(reinterpret_cast<void*>(cam + 0x190), target, sizeof(target)))
        return false;
    const float dx = target[0] - eye[0], dz = target[2] - eye[2];
    if (dx * dx + dz * dz < 1e-4f) return false;
    yaw = std::atan2(dx, dz);
    pitch = std::atan2(target[1] - eye[1], std::sqrt(dx * dx + dz * dz));
    return true;
}

// Player 1's pad index (P+0x2D9C), the one the game reads his buttons with: 1 for a local player in the game's slot 1
// (user, 2026-10-26: Jill in Desperate Escape could not walk while aiming nor use the RE6 locomotion, his
// buttons read on pad 0).
int Player1Pad() {
    uint8_t pad = 0;
    const uintptr_t p = actors::Player(0);
    return p && mem::Read(p + 0x2D9C, pad) && pad < 4 ? pad : 0;
}

// Player 1 plays with a pad (the game's own test, VA 0x799AF0 on his pad P+0x2D9C).
bool Player1PadInUse() { return PadInUse(actors::Player(0)); }
// Player 1's aim (0x0C; with knifeToo the knife aim 0x0D too) held as the game reads it: the button queries on the keyboard, on a pad its held
// mask (input +0x51C: aim 0x800, knife aim 0x400) - a pad never goes through the queries (user, 2026-11-19: "on the pad the aim interrupts
// neither the shell-by-shell reloads nor the knife's block, with the mouse it does").
bool Player1AimHeld(bool knifeToo) {
    const int pad = Player1Pad();
    if (GameButtonHeld(0x0C, pad) || GameButtonHeld(0x0C, -1) || (knifeToo && (GameButtonHeld(0x0D, pad) || GameButtonHeld(0x0D, -1))))
        return true;
    const uintptr_t p = actors::InGame() ? actors::Player(0) : 0;
    const uintptr_t input = p ? InputBlock(p) : 0;
    uint32_t held = 0;
    return input && PadInUse(p) && mem::Read(input + 0x51C, held) && (held & (knifeToo ? 0xC00u : 0x800u)) != 0;
}
bool Player2PadInUse() { return Player2Local() && PadInUse(actors::Player(1)); }  // a person playing player 2 here, on a pad

// The direction player 1 holds (forward, left: -1..1), from the left stick on a pad (its directions never go through
// the button queries), from the direction buttons otherwise. For the dodges (swaps.cpp; user, 2026-10-23: the aim dodge
// did nothing on a pad).
// Read as the player really holds them: "Déplacement selon la direction (RE6)" shows the game forward only.
void Player1Direction(float& forward, float& left) {
    forward = left = 0.0f;
    const uintptr_t p = actors::Player(0);
    if (!p) return;
    if (PadInUse(p)) {
        float x = 0.0f, y = 0.0f;
        hooks::PadLeftStick(x, y);
        if (x * x + y * y < 0.25f * 0.25f) return;
        forward = y;
        left = -x;
        return;
    }
    forward = (RawButtonHeld(0x00, Player1Pad()) ? 1.0f : 0.0f) - (RawButtonHeld(0x01, Player1Pad()) ? 1.0f : 0.0f);
    left = (RawButtonHeld(0x02, Player1Pad()) ? 1.0f : 0.0f) - (RawButtonHeld(0x03, Player1Pad()) ? 1.0f : 0.0f);
}

// Player 2 played by a person on this computer: the direction held on its own device (its pad's left stick from its input block, else its
// direction keys through the game's queries with its pad index).
void Player2Direction(float& forward, float& left) {
    forward = left = 0.0f;
    const uintptr_t p = actors::Player(1);
    uint8_t pad = 0;
    if (!p || !mem::Read(p + 0x2D9C, pad) || pad > 3) return;
    if (PadInUse(p)) {
        float stick[2]{};
        const uintptr_t input = InputBlock(p);
        if (!input || !mem::SafeRead(reinterpret_cast<void*>(input + 0x410), stick, sizeof(stick)) ||
            stick[0] * stick[0] + stick[1] * stick[1] < 0.25f * 0.25f)
            return;
        forward = stick[1];
        left = -stick[0];
        return;
    }
    forward = (RawButtonHeld(0x00, pad) ? 1.0f : 0.0f) - (RawButtonHeld(0x01, pad) ? 1.0f : 0.0f);
    left = (RawButtonHeld(0x02, pad) ? 1.0f : 0.0f) - (RawButtonHeld(0x03, pad) ? 1.0f : 0.0f);
}

// features.cpp: whose device a shortcut came from (local co-op, a person playing player 2 on this computer; else -1: every device player 1's):
// the keyboard and mouse are player 2's while it plays without a pad and player 1 with one; the pad keys (XInput's) player 2's in the other
// case.
int ShortcutDeviceOwner(bool padKey) {
    if (!actors::InGame() || !Player2Local() || !actors::Player(1)) return -1;
    const bool pad1 = PadInUse(actors::Player(0)), pad2 = PadInUse(actors::Player(1));
    return (padKey ? pad2 && !pad1 : !pad2 && pad1) ? 1 : 0;
}

bool Re6LocomotionOn();  // below
bool FirstPersonOn();    // camera.cpp: "Vue à la première personne" (the free camera and the RE6 locomotion stand aside)
bool FirstPersonHidesSheath(uintptr_t player);  // camera.cpp: player 1 seen in the first person now

// The direction held relative to player 1's body (forward, left), for the dodges (swaps.cpp; user, 2026-10-27: the
// dodge read his movement, so in an animation that does not move him a quick duck came instead of a roll): the keys
// are relative to him (the mouse turns him), the pad's stick and the keys of "Déplacement selon la direction (RE6)"
// relative to the camera (as the walk during actions).
// The world yaw of the direction held (the camera's frame as Player1BodyDirection, else his body's); false when none is held.
bool Player1InputYaw(float& out) {
    float f = 0.0f, r = 0.0f;
    Player1Direction(f, r);
    const uintptr_t p = actors::Player(0);
    if (!p || (f == 0.0f && r == 0.0f)) return false;
    const float yaw = Wrap(QuatYaw(p) + ParentYaw(p));
    float base = yaw;
    if ((PadInUse(p) || Re6LocomotionOn()) && !CameraYaw(base)) base = yaw;
    const float mx = std::sin(base) * f + std::cos(base) * r, mz = std::cos(base) * f - std::sin(base) * r;
    out = std::atan2(mx, mz);
    return true;
}

void Player1BodyDirection(float& forward, float& left) {
    float f = 0.0f, r = 0.0f;
    Player1Direction(f, r);
    forward = f;
    left = r;
    const uintptr_t p = actors::Player(0);
    if (!p || (f == 0.0f && r == 0.0f) || (!PadInUse(p) && !Re6LocomotionOn())) return;
    // The camera's yaw is the world's: his body's too (on a boat the quaternion is the boat's: user, 2026-10-29, the
    // dodges came 90 degrees off).
    const float yaw = Wrap(QuatYaw(p) + ParentYaw(p));
    float base = yaw;
    if (!CameraYaw(base)) return;
    const float mx = std::sin(base) * f + std::cos(base) * r, mz = std::cos(base) * f - std::sin(base) * r;
    forward = mx * std::sin(yaw) + mz * std::cos(yaw);
    left = mx * std::cos(yaw) - mz * std::sin(yaw);
}

// For the parry (parry.cpp): with a pad its buttons only reach the game through the held mask (knife aim 0x400, fire
// 0x8000). Returns false on the keyboard (the button queries work there).
bool PadHeldMask(uint32_t& mask) {
    if (!g_maskCall || !g_maskCall->IsApplied() || !PadInUse(actors::Player(0))) return false;
    mask = g_heldMask.load(std::memory_order_relaxed);
    return true;
}

// "Réticule à la manette" (patch_features.cpp) switches the mouse-like pad aim on and sets its speed.
bool SetPadMouseAim(bool on) {
    if (on && !EnsureMaskHook()) return false;
    g_padMouseAim = on;
    if (!on) {
        SetZoneZero(false);
        ReleaseMaskHook();
    }
    return true;
}

// The quick shots and the fire key (quick_knife.cpp) need the pad's held mask.
// "Roulade arrière au sol" (wesker_moves.cpp) reads the pad's real run bit (user: "pad compatible").
bool UsePadMaskForGroundRoll(bool on) {
    g_groundRollMask = on;
    if (on) return EnsureMaskHook();
    ReleaseMaskHook();
    return true;
}

bool UsePadMaskForQuickShot(bool on) {
    g_quickShotMask = on;
    if (on) return EnsureMaskHook();
    ReleaseMaskHook();
    return true;
}


// The pad's aim through the game's own mouse aim (user, 2026-11-06: the mouse's rendering with a pad - the camera leading,
// Chris following with his turning steps, the same top for the camera and the weapon). The on-foot aim reads the mouse's
// virtual stick (input +0x6E8 direction in degrees, +0x6EC amount; +0x6F4 / +0x6F8 dx / dy) behind VA 0xB5C4F0 ("keyboard
// / mouse": !pad in use for the local player) at VA 0xB8BA7F / 0xB8BCED / 0xB8BEBF / 0xB8C028 / 0xB8C6A6 / 0xB8C78A; the
// aim camera's basis from the aim angles behind the "pad in use" calls VA 0xB751BC, its height from P+0x2908 behind VA
// 0x8455A1. The mask builder VA 0xC6E150 fills that virtual stick from the mouse (sMouse [RVA 0xE49C78] +0x2C / +0x30, at
// VA 0xC6E482: on its object input +0x4E8, +0x200 = -atan2(dx, -dy) in degrees, +0x204 = |(dx, dy)|, +0x20C / +0x210 =
// dx / dy, all times the mouse setting) and zeroes it with a pad. While player 1 aims on foot with a pad and the rule
// wants it (camera.cpp), those calls answer "mouse", the right stick is hidden from the game and fills the virtual stick
// after the mask builder (AfterMaskBuild) as mouse counts.
std::atomic<bool> g_padMouseWay{ false };     // camera.cpp's rule: the mouse's rendering for the pad
std::atomic<bool> g_padMouseWayNow{ false };  // game thread: on this frame
// The reverse (user, 2026-11-08: "Souris : rendu manette avec le laser"): the mouse with its laser through the game's pad aim
// (camera on the body, height from P+0x2DC8, the laser in the free zone), its counts added to the zone and the pitch.
std::atomic<bool> g_mouseLaserWay{ false };
std::atomic<bool> g_mouseLaserNow{ false };
bool MouseLaserNow() { return g_mouseLaserNow.load(std::memory_order_relaxed); }
std::deque<mem::Patch> g_padMouseCalls;
LARGE_INTEGER g_padMouseLast{};

using KeyboardMouseFn = bool(__fastcall*)(void* player, void* edx);
using PadInUseQueryFn = bool(__fastcall*)(void* bioPad, void* edx, int index);

bool __fastcall AimSiteKeyboardMouse(void* player, void* edx) {
    if (reinterpret_cast<uintptr_t>(player) == actors::Player(0)) {
        if (g_mouseLaserNow.load(std::memory_order_relaxed)) return false;
        if (g_padMouseWayNow.load(std::memory_order_relaxed)) return true;
    }
    return reinterpret_cast<KeyboardMouseFn>(mem::Rva(0x75C4F0))(player, edx);
}
// The tests only the mouse's way through the pad's aim changes.
bool __fastcall AimSiteMouseLaserKeyboard(void* player, void* edx) {
    if (g_mouseLaserNow.load(std::memory_order_relaxed) && reinterpret_cast<uintptr_t>(player) == actors::Player(0)) return false;
    return reinterpret_cast<KeyboardMouseFn>(mem::Rva(0x75C4F0))(player, edx);
}
// The control type (VA 0xCEE1B0, thiscall(config, 0) ret 4: 1 while the game takes the mouse as used, [RVA 0xE3457C]
// +0x3085, else the options' +0x5C - 0 with a pad): 1 at the aim's sites, as with the mouse (recorded 2026-11-07: the zone,
// VA 0xB87A81, only follows the mouse's aim with 1 - with 0 Chris stood still, the zone 0, P+0x2A10 still).
using ControlTypeFn = int(__fastcall*)(void* config, void* edx, int which);
int __fastcall AimSiteControlType(void* config, void* edx, int which) {
    if (g_mouseLaserNow.load(std::memory_order_relaxed) && which == 0) return 0;
    if (g_padMouseWayNow.load(std::memory_order_relaxed) && which == 0) return 1;
    return reinterpret_cast<ControlTypeFn>(mem::Rva(0x8EE1B0))(config, edx, which);
}
bool __fastcall AimSitePadInUse(void* bioPad, void* edx, int index) {
    if (g_mouseLaserNow.load(std::memory_order_relaxed) && index == Player1Pad()) return true;
    if (g_padMouseWayNow.load(std::memory_order_relaxed)) return false;
    return reinterpret_cast<PadInUseQueryFn>(mem::Rva(0x399AF0))(bioPad, edx, index);
}

// The actions of the aim those call sites answer for.
bool PadWayAimAction(uint32_t action) {
    return (action >= 0x1B && action <= 0x1E) || (action >= 0x22 && action <= 0x27 && action != 0x24);
}

bool EnsurePadMouseCalls() {
    if (!g_padMouseCalls.empty()) return true;
    const auto call = [](uintptr_t siteRva, uintptr_t targetRva, void* replacement) {
        uint8_t* site = mem::Rva(siteRva);
        auto rel = [site](uintptr_t to) {
            const int32_t r = static_cast<int32_t>(to - reinterpret_cast<uintptr_t>(site + 5));
            return std::vector<uint8_t>{ 0xE8, static_cast<uint8_t>(r), static_cast<uint8_t>(r >> 8),
                                         static_cast<uint8_t>(r >> 16), static_cast<uint8_t>(r >> 24) };
        };
        g_padMouseCalls.emplace_back("pad aim through the mouse's", site, rel(reinterpret_cast<uintptr_t>(mem::Rva(targetRva))),
                                     rel(reinterpret_cast<uintptr_t>(replacement)));
    };
    // The aim's turn and zone (the function VA 0xB86CD0: the pad's speed VA 0xB877FC, the zone VA 0xB87A27; recorded
    // 2026-11-06 23:50: with only the virtual stick's readers redirected the aim turned but Chris stood still) and the
    // virtual stick's readers.
    // Not VA 0xB8C37C / 0xB85E72 / 0xB86D7B / 0xB873F8 / 0xB878A0 (2026-11-08): they run the mouse's own correction (VA
    // 0xB85E50: the aim point in the camera's frame as a stick) and Chris spun, 350 degrees an update, the zone at its limits
    // (research/pad_aim/rec16.txt). Chris's aim is put on the camera's instead: PadMouseWayPinAim.
    for (uintptr_t site : { 0x786ED4u, 0x7871AAu, 0x78731Du, 0x78737Eu, 0x787478u, 0x7875BBu,
                            0x787A64u, 0x787D6Cu, 0x787F12u, 0x788045u, 0x788192u, 0x788262u, 0x7882FEu, 0x78832Du, 0x78837Eu,
                            0x78BA7Fu, 0x78BCEDu, 0x78BEBFu, 0x78C028u, 0x78C6A6u, 0x78C78Au,
                            // the input's mouse turn (VA 0xB8AD2F, reads the virtual stick at VA 0xB8AD69 / 0xB8AD71):
                            // P+0x2A10, Chris turned to it with his turning steps (2026-11-07: he stood still without it)
                            0x78AD2Fu })
        call(site, 0x75C4F0, reinterpret_cast<void*>(&AimSiteKeyboardMouse));
    // The crosshair's colour (user, 2026-11-08: never green, never red on a target with the pad): VA 0xB76C22 skips it with
    // a pad (VA 0xB76D5C: 0xB69280's result to [P+0x2640]+0x374), VA 0xB671DE gives the target test the weapon's point
    // instead of the mouse's aim point P+0x2850.
    for (uintptr_t site : { 0x7751BCu, 0x4455A1u, 0x776C22u, 0x7671DEu })
        call(site, 0x399AF0, reinterpret_cast<void*>(&AimSitePadInUse));
    // The other "keyboard / mouse" tests of the aim, for the mouse through the pad's aim only.
    for (uintptr_t site : { 0x786D7Bu, 0x7873F8u, 0x7878A0u, 0x78C37Cu, 0x7848ECu, 0x784A07u, 0x784CD4u, 0x7858E3u, 0x78A648u,
                            0x78B053u, 0x78B135u, 0x78B526u, 0x78B75Eu, 0x78CA54u, 0x78CBC4u })
        call(site, 0x75C4F0, reinterpret_cast<void*>(&AimSiteMouseLaserKeyboard));
    // Not VA 0xB751ED / 0xB75379 (2026-11-08): they answered 1 where the game chooses the aim block's way P+0x291F (its test VA
    // 0xB67916, only VA 0xB7538C writes 1): with 1 the left stick turned the aim and the right one stopped, until a real
    // mouse aim gave it 0 back (user: "as soon as I touch the left stick the right one no longer answers").
    for (uintptr_t site : { 0x78AD50u, 0x78C6C3u, 0x78C857u })
        call(site, 0x8EE1B0, reinterpret_cast<void*>(&AimSiteControlType));
    // Given back at the unload (2026-11-06 23:56: without it they still called this DLL once freed and the game crashed
    // at the hot reload - the 2026-10-27 lesson, every call into the DLL needs its restore).
    OnRestore([] {
        g_padMouseWayNow = false;
        g_mouseLaserNow = false;
        hooks::HidePadRightXForAim(false);
        hooks::HidePadLeftForAim(false);
        for (mem::Patch& patch : g_padMouseCalls) patch.Restore();
    });
    bool ok = true;
    for (mem::Patch& patch : g_padMouseCalls) ok = patch.Apply() && ok;
    if (!ok) {
        for (mem::Patch& patch : g_padMouseCalls) patch.Restore();
        LOG("pad aim through the mouse's: a call site was not the expected one");
        return false;
    }
    return true;
}

constexpr float kMouseWayGain = 40.0f;  // the game's turn per virtual stick unit is 40 times its parameter (measured, see below)

// The limits the aim function uses, degrees (VA 0xB87213 / 0xB87221 by the weapon's table line, else VA 0xB8734C / 0xB8735A).
bool AimPitchLimits(uintptr_t p, float& up, float& down) {
    up = 69.6f;
    down = 71.6f;
    mem::Read(reinterpret_cast<uintptr_t>(mem::Rva(0xDB5994)), up);
    mem::Read(reinterpret_cast<uintptr_t>(mem::Rva(0xDB5998)), down);
    using RecordFn = uintptr_t(__fastcall*)(void*, void*, int);
    const uintptr_t record = reinterpret_cast<RecordFn>(mem::Rva(0x84B700))(reinterpret_cast<void*>(p + 0x21A0), nullptr, 0xE);
    uint32_t id = 0;
    if (record && mem::Read(record + 4, id) && (id & 0xFF00) == 0x100) {
        const uintptr_t line = reinterpret_cast<uintptr_t>(mem::Rva(0xDB5170)) + (id & 0xFF) * 0x140;
        mem::Read(line + 0xA4, up);
        mem::Read(line + 0xA8, down);
    }
    return up > 1.0f && down > 1.0f;
}

// The mouse through the game's pad aim: its counts (the virtual stick the mask builder just filled) added where the pad's
// right stick would be integrated (input +0x4B4 the free zone in degrees, past it the game turns Chris; +0x4B8 the pitch).
void MouseLaserStep(uintptr_t object, uintptr_t p) {
    const uintptr_t input = InputBlock(p);
    uintptr_t params = 0;
    float dx = 0.0f, dy = 0.0f;
    if (!input || !mem::Read(reinterpret_cast<uintptr_t>(mem::Rva(0xDB27B4)), params) || !params || !mem::Read(object + 0x20C, dx) ||
        !mem::Read(object + 0x210, dy) || (dx == 0.0f && dy == 0.0f))
        return;
    float perCount = 0.001f, pitchMax = 0.997f;
    mem::Read(params + 0x450, perCount);
    mem::Read(params + 0x29C, pitchMax);
    const float degrees = perCount * kMouseWayGain * 57.2957795f;
    float zone = 0.0f, pitch = 0.0f, up = 0.0f, down = 0.0f;
    if (mem::Read(input + 0x4B4, zone)) mem::Write(input + 0x4B4, zone - dx * degrees);
    if (mem::Read(input + 0x4B8, pitch) && AimPitchLimits(p, up, down)) {
        pitch += dy * degrees / (pitch < 0.0f ? up : down);
        mem::Write(input + 0x4B8, std::max(-pitchMax, std::min(pitchMax, pitch)));
    }
}

// One source for Chris and the camera (user, 2026-11-08: two speeds, however close, drift apart, and up / down Chris went
// further than the camera): the right stick only moves the camera's aim (the virtual stick), Chris's aim is set from it
// before the game's aim function reads it (VA 0xB86CD0, same update). Across, input +0x4B4 = the aim yaw P+0x2A24 less his
// body's: within the free zone he stays, past it the game turns him by the excess (input +0x454, VA 0xB87C87), as the mouse
// (recorded: the zone is the aim less the body, +-6.93). Up / down, input +0x4B8 = the camera's pitch over the weapon's
// limit (recorded with the mouse, research/pad_aim/rec4-5: -pitch / 71.6 down, -pitch / its limit up; 0.909 at -64.2).
void PadMouseWayPinAim(uintptr_t p, float dt) {
    const uintptr_t input = InputBlock(p);
    uintptr_t params = 0;
    if (!input || !mem::Read(reinterpret_cast<uintptr_t>(mem::Rva(0xDB27B4)), params) || !params) return;
    float zone = 6.93f, pitchMax = 0.997f;
    mem::Read(params + 0x2AC, zone);
    mem::Read(params + 0x29C, pitchMax);
    float aimYaw = 0.0f;
    if (mem::Read(p + 0x2A24, aimYaw)) {
        constexpr float kMaxTurnDegrees = 540.0f;  // a second: a camera far behind him at the aim's start is not a jump
        // A left-handed player (P+0x1AF9 1: Sheva, or "Main inversée"; user, 2026-11-19 / 24: "aiming left-handed on the pad, Chris is not
        // aligned with the crosshair"): the game twists the upper body by the zone with the mirrored aim motions the wrong way (measured:
        // the camera on the aim within 1 degree, the zone ~6, the gun ~10 degrees off) - as the mouse does (its zone stays 0, recorded), his
        // body turned to the aim and the zone 0. (Writing the zone negated instead made him tremble and turn round.)
        uint8_t handed = 0;
        mem::Read(p + 0x1AF9, handed);
        if (handed == 1) {
            SetBodyYaw(p, Wrap(aimYaw - ParentYaw(p)));
            mem::Write(input + 0x4B4, 0.0f);
        } else {
            const float behind = Wrap(aimYaw - Wrap(QuatYaw(p) + ParentYaw(p))) * 57.2957795f;
            const float reach = zone + kMaxTurnDegrees * dt;
            mem::Write(input + 0x4B4, std::max(-reach, std::min(reach, behind)));
        }
    }
    float eye[3]{}, cameraYaw = 0.0f, cameraPitch = 0.0f;
    if (!CameraRay(eye, cameraYaw, cameraPitch)) return;
    float up = 0.0f, down = 0.0f;
    if (!AimPitchLimits(p, up, down)) return;
    const float degrees = cameraPitch * 57.2957795f;
    const float pitch = -degrees / (degrees > 0.0f ? up : down);
    mem::Write(input + 0x4B8, std::max(-pitchMax, std::min(pitchMax, pitch)));
}

// Mask builder (game thread): on or off for this frame, and the virtual stick from the right stick.
void PadMouseWayStep(uintptr_t object) {
    const uintptr_t p = actors::Player(0);
    uint32_t action = 0;
    const bool aiming = p && actors::OnFoot(p) && mem::Read(p + 0x10E0, action) && PadWayAimAction(action);
    const bool pad = aiming && PadInUse(p);
    const bool on = g_padMouseWay.load(std::memory_order_relaxed) && pad;
    const bool mouseLaser = g_mouseLaserWay.load(std::memory_order_relaxed) && aiming && !pad;
    // The camera snap at the reload (user, 2026-11-10: "a strange camera snap at the reload", several times; research log "reload turn
    // research"): through the pad's aim the game left the mouse's yaw P+0x2A10 where it was before the aim (as with a pad), so the normal
    // camera came back 70-160 degrees off Chris when the aim was lowered, and jumped onto him when the reload's mouse turn set P+0x2A10
    // from his body. And in the aim's end 0x1D the counts still went into the free zone, which the game no longer turns him by there:
    // up to 164 degrees piled up (logged; its limit is 6.93). Now P+0x2A10 follows his body all through that aim, as the mouse's own
    // code keeps it, the aim's end takes no counts, and the zone is brought back within its limit when this way ends.
    if (mouseLaser != g_mouseLaserNow.load(std::memory_order_relaxed)) {
        g_mouseLaserNow = mouseLaser;
        LOG("mouse aim through the pad's: %s (action %X)", mouseLaser ? "on" : "off", action);
        uintptr_t params = 0;
        float limit = 6.93f, zone = 0.0f;
        const uintptr_t input = p ? InputBlock(p) : 0;
        if (!mouseLaser && input && mem::Read(input + 0x4B4, zone)) {
            if (mem::Read(reinterpret_cast<uintptr_t>(mem::Rva(0xDB27B4)), params) && params) mem::Read(params + 0x2AC, limit);
            if (std::fabs(zone) > limit) mem::Write(input + 0x4B4, zone > 0.0f ? limit : -limit);
        }
    }
    if (mouseLaser) {
        if (action != 0x1D) MouseLaserStep(object, p);
        mem::Write(p + 0x2A10, QuatYaw(p));
    }
    LARGE_INTEGER now{}, freq{};
    QueryPerformanceCounter(&now);
    QueryPerformanceFrequency(&freq);
    float dt = g_padMouseLast.QuadPart ? static_cast<float>(now.QuadPart - g_padMouseLast.QuadPart) / static_cast<float>(freq.QuadPart)
                                       : 0.0f;
    g_padMouseLast = now;
    if (on != g_padMouseWayNow.load(std::memory_order_relaxed)) {
        // The right stick only feeds the virtual stick: seen by the game it would move Chris's aim as well. The left stick
        // is the walk's (user, 2026-11-08: through the mouse's way the game turned the aim with it, as with the direction keys).
        hooks::HidePadRightXForAim(on);
        hooks::HidePadLeftForAim(on);
        g_padMouseWayNow = on;
        LOG("pad aim through the mouse's: %s (action %X)", on ? "on" : "off", action);
    }
    if (!on) return;
    if (dt > 0.05f) dt = 0.05f;
    // As mouse counts: the turn the game's pad aim reaches at full tilt (parameter +0x2D0, 57.9 degrees / s, scaled by
    // "Sensibilité de visée (manette)") through the mouse's multiplier (+0x450, 0.001 a count, scaled by "Sensibilité de
    // visée (souris)"), divided by kMouseWayGain: measured 2026-11-06 23:50, the aim turned ~40 times faster than that
    // (research/pad_aim/rec7.txt: 40-80 degrees every 12 ms).
    uintptr_t params = 0;
    float padSpeed = 57.9f, perCount = 0.001f;
    if (mem::Read(reinterpret_cast<uintptr_t>(mem::Rva(0xDB27B4)), params) && params) {
        mem::Read(params + 0x2D0, padSpeed);
        mem::Read(params + 0x450, perCount);
    }
    if (!(perCount > 1e-6f)) perCount = 0.001f;
    const float counts = padSpeed * 0.0174532925f / perCount * dt / kMouseWayGain;
    const float dx = hooks::PadRightX() * counts, dy = -hooks::PadRightY() * counts;
    const float angle = dx == 0.0f && dy == 0.0f ? 0.0f : -std::atan2(dx, -dy) * 57.2957795f;
    mem::Write(object + 0x200, angle);
    mem::Write(object + 0x204, std::sqrt(dx * dx + dy * dy));
    mem::Write(object + 0x20C, dx);
    mem::Write(object + 0x210, dy);
    PadMouseWayPinAim(p, dt);
}

// Wanted by camera.cpp's rule (render thread): the call sites and the mask builder's hook installed then.
bool PadMouseWayWanted() { return g_padMouseWay.load(std::memory_order_relaxed) || g_mouseLaserWay.load(std::memory_order_relaxed); }
bool PadMouseWayNow() { return g_padMouseWayNow.load(std::memory_order_relaxed); }
void SetPadMouseWay(bool on) {
    if (on == g_padMouseWay.load(std::memory_order_relaxed)) return;
    if (on && (!EnsureMaskHook() || !EnsurePadMouseCalls())) return;
    g_padMouseWay = on;
    if (!on) ReleaseMaskHook();
}
void SetMouseLaserWay(bool on) {
    if (on == g_mouseLaserWay.load(std::memory_order_relaxed)) return;
    if (on && (!EnsureMaskHook() || !EnsurePadMouseCalls())) return;
    g_mouseLaserWay = on;
    if (!on) {
        g_mouseLaserNow = false;
        ReleaseMaskHook();
    }
}

// The parry (parry.cpp) needs the pad's held mask.
bool UsePadMaskForParry(bool on) {
    g_parryMask = on;
    if (on) return EnsureMaskHook();
    ReleaseMaskHook();
    return true;
}

namespace {
// Free camera standing still (user, 2026-10-23): the mouse / right stick turns the camera around Chris while he stands,
// and he turns to the camera when he moves. Recorded with the mouse: the camera follows the mouse's yaw P+0x2A10 (0.03
// rad behind) and the body follows it through the turns in place 7 / 8. The mouse code (VA 0xB8AD98..0xB8AFE7) adds the
// counts to P+0x2A10; while it is more than 5 degrees ([VA 0xF6EB78]) from the body it sets P+0x2A14 and the turn mask
// 4 / 8 (VA 0xB8AFDD / 0xB8AFE7) that turns him, and with P+0x2A14 clear it first brings P+0x2A10 back within 5 degrees
// of the body (VA 0xB8ADAF..0xB8ADF3). Standing still (wait 0, no direction held) both are jumped over: the mouse only
// turns the camera. On a pad the game already turns the camera alone with the right stick while he stands (the mouse
// code is not run; the pad part is to do). Leaving the stand, the body turns to the camera: at once for the aim, at
// kAlignSpeed for a move.
// Pad (user, 2026-10-23: the right stick like the mouse): there the right stick turned Chris in place (actions 7 / 8,
// recorded) and the camera followed his body. The camera follows P+0x2A10 only while P+0x2A15 is set (VA 0xB74530):
// the mouse code sets it every frame (VA 0xB8AFCD) and it is cleared before the next frame's input (VA 0xB74B56); a pad
// skips the mouse code (je at VA 0xB8AD36 after the keyboard / mouse test VA 0xB5C4F0), so P+0x2A10 stays stale and
// setting P+0x2A15 from here was cleared before use (user: the camera no longer moved). While he stands or turns to the
// camera, the pad runs the mouse code too (that je becomes nops, with the same patches as the mouse); the right stick's
// horizontal axis is hidden from the game (hooks::HidePadRightX) and turns P+0x2A10 at the game's pad turn speed.
// The camera's use of P+0x2A10 (VA 0xB74530, in the player update VA 0xB74040) is also skipped on a pad (jne at VA
// 0xB744D6 after the pad test VA 0x799AF0; traced: P+0x2A15 set by the mouse code but never read): nops too.
// Standing includes the turns in place 7 / 8 (the right stick turned him before it was hidden: he stayed turning).
// Moving, the game copies the body's yaw into P+0x2A10 every frame (traced: VA 0xB8AFBB, 528 writes, the path taken
// when P+0x2D84 bit 5 is clear) and the camera came back behind Chris (user: "Chris must turn to catch the camera"):
// while he turns to it that store is dropped (fstp st(0)), so the camera keeps its yaw until he faces it.
// Sites both players run (the player in esi: the mouse code VA 0xB8AD2F.., the player update VA 0xB74040) patched for chosen players
// only (local co-op, user, 2026-11-19: "go through every option one by one and apply it to player 2 when a person plays it"; before,
// a byte patch there changed both players - the AI partner included): the site's region (whole instructions, 5 bytes at least; no
// direct branch of the image lands inside one, checked) jumps to a cave running the patched instructions when esi is one of its two
// players (player 1, player 2: Set), the game's own otherwise, the flags kept around the test (pushfd / popfd); branches re-encoded
// to their absolute targets. The jump stays once made (no game code rewritten in play, only the players), given back at the unload
// (the cave never freed: the game may be inside it, it needs nothing from the DLL). The players followed every frame (FollowPlayer-
// Patches: their objects are made again by a level or a co-op join).
struct CodeOp {
    std::vector<uint8_t> bytes;  // raw bytes, or empty for a branch:
    int cc = -1;                 // -1 jmp, 0..15 a jcc's condition
    uintptr_t va = 0;            // its target
};
CodeOp Raw(std::vector<uint8_t> bytes) { return { std::move(bytes) }; }
CodeOp Jcc(int cc, uintptr_t va) { return { {}, cc, va }; }
CodeOp Jmp(uintptr_t va) { return { {}, -1, va }; }
constexpr int kJe = 0x4, kJne = 0x5, kJbe = 0x6;

class PlayerPatch;
std::vector<PlayerPatch*> g_playerPatches;

class PlayerPatch {
public:
    PlayerPatch(const char* name, uintptr_t va, std::vector<uint8_t> region, std::vector<CodeOp> game, std::vector<CodeOp> ours)
        : name_(name), va_(va), region_(std::move(region)), game_(std::move(game)), ours_(std::move(ours)) {}
    // who: 0 player 1, 1 player 2.
    void Set(int who, bool on) {
        if (on && !players_ && !Make()) return;
        want_[who] = on;
        if (players_) players_[who] = on ? actors::Player(who) : 0;
    }
    bool On(int who) const { return players_ && want_[who]; }
    void Follow() {
        if (!players_) return;
        for (int who = 0; who < 2; ++who) {
            const uintptr_t p = want_[who] ? actors::Player(who) : 0;
            if (players_[who] != p) players_[who] = p;
        }
    }
    void Release() {
        want_[0] = want_[1] = false;
        if (players_) players_[0] = players_[1] = 0;
        if (site_) site_->Restore();
    }

private:
    bool Make();
    const char* name_;
    uintptr_t va_;
    std::vector<uint8_t> region_;
    std::vector<CodeOp> game_, ours_;
    volatile uintptr_t* players_ = nullptr;  // in the cave
    bool want_[2]{};
    mem::Patch* site_ = nullptr;
    bool failed_ = false;
};

bool PlayerPatch::Make() {
    if (failed_) return false;
    failed_ = true;  // until made
    auto* cave = static_cast<uint8_t*>(VirtualAlloc(nullptr, 0x100, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
    if (!cave) return false;
    auto* players = reinterpret_cast<uintptr_t*>(cave + 0xF0);
    const uintptr_t at = reinterpret_cast<uintptr_t>(cave);
    std::vector<uint8_t> c;
    auto put32 = [&](uint32_t v) {
        for (int i = 0; i < 4; ++i) c.push_back(static_cast<uint8_t>(v >> (8 * i)));
    };
    auto branch = [&](int cc, uintptr_t va) {
        if (cc < 0) {
            c.push_back(0xE9);
        } else {
            c.push_back(0x0F);
            c.push_back(static_cast<uint8_t>(0x80 | cc));
        }
        const uintptr_t target = reinterpret_cast<uintptr_t>(mem::Rva(va - 0x400000));
        put32(static_cast<uint32_t>(target - (at + c.size() + 4)));
    };
    auto variant = [&](const std::vector<CodeOp>& ops) {
        for (const CodeOp& op : ops) {
            if (op.bytes.empty()) branch(op.cc, op.va);
            else c.insert(c.end(), op.bytes.begin(), op.bytes.end());
        }
        branch(-1, va_ + region_.size());
    };
    std::vector<size_t> toOurs;
    c.push_back(0x9C);  // pushfd
    for (int who = 0; who < 2; ++who) {
        c.insert(c.end(), { 0x3B, 0x35 });  // cmp esi, [players + who]
        put32(static_cast<uint32_t>(reinterpret_cast<uintptr_t>(players + who)));
        c.insert(c.end(), { 0x0F, 0x84 });  // je ours
        toOurs.push_back(c.size());
        put32(0);
    }
    c.push_back(0x9D);  // popfd
    variant(game_);
    const size_t ours = c.size();
    c.push_back(0x9D);  // popfd
    variant(ours_);
    for (const size_t from : toOurs) {
        const int32_t rel = static_cast<int32_t>(ours - (from + 4));
        std::memcpy(&c[from], &rel, sizeof(rel));
    }
    if (c.size() > 0xF0) {
        LOG("%s: cave too long (%zu bytes)", name_, c.size());
        return false;
    }
    std::memcpy(cave, c.data(), c.size());
    players[0] = players[1] = 0;
    FlushInstructionCache(GetCurrentProcess(), cave, 0x100);
    uint8_t* const site = mem::Rva(va_ - 0x400000);
    const int32_t jump = static_cast<int32_t>(at - (reinterpret_cast<uintptr_t>(site) + 5));
    std::vector<uint8_t> patched = { 0xE9 };
    for (int i = 0; i < 4; ++i) patched.push_back(static_cast<uint8_t>(jump >> (8 * i)));
    patched.resize(region_.size(), 0x90);
    site_ = new mem::Patch(name_, site, region_, patched);
    if (!site_->Apply()) {
        LOG("%s: the site is not the expected one (%s)", name_, mem::Hex(site, region_.size()).c_str());
        return false;
    }
    static bool registered = false;
    if (!registered) {
        registered = true;
        OnRestore([] {
            for (PlayerPatch* patch : g_playerPatches) patch->Release();
        });
    }
    g_playerPatches.push_back(this);
    players_ = players;
    failed_ = false;
    LOG("%s: per-player cave at %p", name_, cave);
    return true;
}

void FollowPlayerPatches() {
    for (PlayerPatch* patch : g_playerPatches) patch->Follow();
}

// Local co-op: the keyboard and mouse are player 2's while a person plays it on this computer without a pad and player 1 has one (the
// game's keyboard reads without a pad index go to it, quick_knife.cpp HookQuery); in pure solo, or player 1 on the keyboard, player 1's.
void FollowKeyboardOwner() {
    const bool coop = actors::InGame() && Player2Local() && actors::Player(1);
    const bool pad1 = coop && PadInUse(actors::Player(0)), pad2 = coop && PadInUse(actors::Player(1));
    const bool p2 = coop && pad1 && !pad2, padP2 = coop && pad2 && !pad1;
    static bool was = false, padWas = false;
    if (p2 != was) LOG("local co-op: the keyboard and mouse are player %d's", p2 ? 2 : 1);
    if (padP2 != padWas) LOG("local co-op: the pad is player %d's", padP2 ? 2 : 1);
    was = p2;
    padWas = padP2;
    SetKeyboardPlayer2(p2);
    // The options' own key reads (player 1's) see nothing of player 2's device (hotkeys.cpp).
    hotkeys::SetOtherPlayerDevices(p2, padP2);
}

const std::vector<uint8_t> kMovssEsp3C = { 0xF3, 0x0F, 0x11, 0x4C, 0x24, 0x3C };       // VA 0xB8ADA7 movss [esp+0x3C], xmm1
const std::vector<uint8_t> kSet2A15 = { 0xC6, 0x86, 0x15, 0x2A, 0x00, 0x00, 0x01 };    // VA 0xB8AFCD mov byte [esi+0x2A15], 1
const std::vector<uint8_t> kStore2A10 = { 0xD9, 0x9E, 0x10, 0x2A, 0x00, 0x00 };        // VA 0xB8AFBB fstp dword [esi+0x2A10]
const std::vector<uint8_t> kSetneCmp = { 0x0F, 0x95, 0xC0, 0x3B, 0xC8 };               // VA 0xB74518 setne al; cmp ecx, eax
const std::vector<uint8_t> kCmp2A15 = { 0x80, 0xBE, 0x15, 0x2A, 0x00, 0x00, 0x00 };    // VA 0xB74530 cmp byte [esi+0x2A15], 0
// The jne at VA 0xB8ADAD (the resync's skip) and the jbe at VA 0xB8AFD4 (the turn's) made jumps; the store at VA 0xB8AFBB an fstp
// st(0); the je at VA 0xB8AD36 and the jne at VA 0xB744D6 dropped.
PlayerPatch g_freeCamResync("free camera: no resync", 0xB8ADA7, { 0xF3, 0x0F, 0x11, 0x4C, 0x24, 0x3C, 0x75, 0x50 },
                            { Raw(kMovssEsp3C), Jcc(kJne, 0xB8ADFF) }, { Raw(kMovssEsp3C), Jmp(0xB8ADFF) });
PlayerPatch g_freeCamTurn("free camera: no turn", 0xB8AFCD, { 0xC6, 0x86, 0x15, 0x2A, 0x00, 0x00, 0x01, 0x76, 0x19 },
                          { Raw(kSet2A15), Jcc(kJbe, 0xB8AFEF) }, { Raw(kSet2A15), Jmp(0xB8AFEF) });
PlayerPatch g_freeCamKeep("free camera: keep the camera yaw", 0xB8AFBB, kStore2A10, { Raw(kStore2A10) }, { Raw({ 0xDD, 0xD8 }) });
PlayerPatch g_freeCamPadMouse("free camera: the pad runs the mouse code", 0xB8AD36, { 0x0F, 0x84, 0xB3, 0x02, 0x00, 0x00 },
                              { Jcc(kJe, 0xB8AFEF) }, {});
PlayerPatch g_freeCamPadCamera("free camera: the pad's camera follows P+0x2A10", 0xB744D6, { 0x0F, 0x85, 0x5E, 0x06, 0x00, 0x00 },
                               { Jcc(kJne, 0xB74B3A) }, {});
// "Déplacement selon la direction (RE6)": the mouse code's moving path (je at VA 0xB8AD92 when P+0x2D84 bit 5 is clear:
// P+0x2A10 = the body, the mouse steers him) never taken, so moving too the mouse turns only the camera.
PlayerPatch g_locoStandPath("RE6 locomotion: the mouse code's standing path", 0xB8AD92, { 0x0F, 0x84, 0x07, 0x02, 0x00, 0x00 },
                            { Jcc(kJe, 0xB8AF9F) }, {});
// Reloads, weapon changes, heals and dodges do not run the mouse code, so P+0x2A15 stays clear and the player update
// (VA 0xB74530) gives the camera the body's yaw: it came back behind him (user, 2026-10-24). There the camera's yaw is
// P+0x2A10 whatever P+0x2A15 (je at VA 0xB74537 nopped), and the resync before it (P+0x2A10 = body when P+0x2A16
// differs from unit +0x18 != 0, je at VA 0xB7451D) is jumped over.
PlayerPatch g_locoCamYaw("RE6 locomotion: the camera follows P+0x2A10", 0xB74530, { 0x80, 0xBE, 0x15, 0x2A, 0x00, 0x00, 0x00, 0x74, 0x11 },
                         { Raw(kCmp2A15), Jcc(kJe, 0xB7454A) }, { Raw(kCmp2A15) });
PlayerPatch g_locoCamNoResync("RE6 locomotion: no camera resync", 0xB74518, { 0x0F, 0x95, 0xC0, 0x3B, 0xC8, 0x74, 0x11 },
                              { Raw(kSetneCmp), Jcc(kJe, 0xB74530) }, { Raw(kSetneCmp), Jmp(0xB74530) });
std::atomic<bool> g_locoOn{ false };
// Their options on, set aside in the first-person view (user, 2026-11-01: "ignore the free idle camera and the RE6
// locomotion in first person, it is weird otherwise"): released once, taken up again after.
bool LocoOn() { return g_locoOn.load(std::memory_order_relaxed) && !FirstPersonOn(); }
bool g_freeCamWasFree = false, g_aligning = false;
float g_freeYaw = 0.0f;  // the camera's yaw (P+0x2A10) while he stood
constexpr float kAlignSpeed = 12.0f;  // rad/s: half a turn in about a quarter of a second
constexpr float kPadTurnSpeed = 2.75f;  // rad/s at full tilt: the game's own pad turn (recorded)

// who: 0 player 1, 1 player 2 (a person in local co-op).
void SetFreeCamPatches(bool on, int who = 0) {
    g_freeCamResync.Set(who, on);
    g_freeCamTurn.Set(who, on);
}

void SetKeepCameraYaw(bool on, int who = 0) { g_freeCamKeep.Set(who, on); }

void SetPadMouseCode(bool on, int who = 0) {
    g_freeCamPadMouse.Set(who, on);
    g_freeCamPadCamera.Set(who, on);
}

std::atomic<bool> g_freeIdleOn{ false };  // "Caméra libre à l'arrêt"
bool FreeIdleOn() { return g_freeIdleOn.load(std::memory_order_relaxed) && !FirstPersonOn(); }  // as LocoOn

// Driving the airboat (action 0x6A, user, 2026-10-28: "with the free camera I want to move it"): the game keeps the
// camera behind the boat. The player update (VA 0xB74500) gives the camera his local yaw (from his rotation, local to
// the boat: P+0x18) unless P+0x2A15 is set, then P+0x2A10 (traced driving: read at VA 0xB74539 every frame); P+0x2A10
// is first reset to the body when P+0x2A16 differs from "has a parent" (je at VA 0xB7451D), and the game's mouse code
// copies the body's yaw into it every frame (VA 0xB8AFBB, its moving path: traced driving, 1223 writes in 10 s). With
// the free camera or the RE6 locomotion on, that copy is dropped (the free camera's g_freeCamKeep), the mouse counts
// (the game's ratio, TurnPerCount) or the right stick turn P+0x2A10, P+0x2A15 and P+0x2A16 set: the camera turns about
// Chris, in the boat's frame, and stays where it was put. Every frame (render thread); while it drives it takes the
// mouse counts (TickAimWalk and the RE6 locomotion leave them).
void TickBoatCamera() {
    static LARGE_INTEGER last{};
    LARGE_INTEGER now{}, freq{};
    QueryPerformanceCounter(&now);
    QueryPerformanceFrequency(&freq);
    float dt = last.QuadPart ? static_cast<float>(now.QuadPart - last.QuadPart) / static_cast<float>(freq.QuadPart) : 0.0f;
    last = now;
    if (dt > 0.1f) dt = 0.1f;
    const uintptr_t p = actors::InGame() ? actors::Player(0) : 0;
    uint32_t action = 0;
    float yaw = 0.0f;
    if (!p || !mem::Read(p + 0x10E0, action) || action != 0x6A || actors::OnFoot(p) || !mem::Read(p + 0x2A10, yaw) ||
        !(FreeIdleOn() || LocoOn())) {
        if (g_boatCamera) {  // out of the driving: the free camera / RE6 locomotion manage it again
            SetKeepCameraYaw(false);
            g_boatCamera = false;
        }
        return;
    }
    SetKeepCameraYaw(true);
    g_boatCamera = true;
    const long dx = hooks::TakeRawMouseX();
    float delta = TurnPerCount() * static_cast<float>(dx);
    if (PadInUse(p)) delta -= kPadTurnSpeed * hooks::PadRightX() * dt;
    mem::Write(p + 0x2A10, Wrap(yaw + delta));
    mem::Write<uint8_t>(p + 0x2A15, 1);
    mem::Write<uint8_t>(p + 0x2A16, 1);
}

// Chris's body only (quaternion and P+0x1024): P+0x2A10, the mouse's yaw, is the one the camera follows.
void SetBodyYaw(uintptr_t p, float yaw) {
    yaw = Wrap(yaw);
    mem::Write(p + 0x1024, Wrap(yaw + ParentYaw(p)));  // the world's (see ParentYaw)
    const float quat[4] = { 0.0f, std::sin(yaw * 0.5f), 0.0f, std::cos(yaw * 0.5f) };
    mem::SafeWrite(reinterpret_cast<void*>(p + 0x40), quat, sizeof(quat));
}

void TickFreeCamera() {
    if (LocoOn()) return;  // the RE6 locomotion runs the camera then
    static LARGE_INTEGER last{};
    LARGE_INTEGER now{}, freq{};
    QueryPerformanceCounter(&now);
    QueryPerformanceFrequency(&freq);
    float dt = last.QuadPart ? static_cast<float>(now.QuadPart - last.QuadPart) / static_cast<float>(freq.QuadPart) : 0.0f;
    last = now;
    if (dt > 0.1f) dt = 0.1f;
    dt *= Player1TimeSpeed();
    const uintptr_t p = actors::InGame() ? actors::Player(0) : 0;
    uint32_t action = 0;
    if (!p || !mem::Read(p + 0x10E0, action)) {
        SetFreeCamPatches(false);
        SetKeepCameraYaw(false);
        SetPadMouseCode(false);
        hooks::HidePadRightX(false);
        g_freeCamWasFree = g_aligning = false;
        return;
    }
    const bool pad = PadInUse(p);
    bool held = false;
    if (pad) {
        float stick[2]{};
        const uintptr_t input = InputBlock(p);
        held = input && mem::SafeRead(reinterpret_cast<void*>(input + 0x410), stick, sizeof(stick)) &&
               stick[0] * stick[0] + stick[1] * stick[1] >= 0.25f * 0.25f;
    } else {
        held = GameButtonHeld(0x00, Player1Pad()) || GameButtonHeld(0x01, Player1Pad()) || GameButtonHeld(0x02, Player1Pad()) || GameButtonHeld(0x03, Player1Pad());
    }
    // Not on RE6's ground (user, 2026-11-10: with an ammunition box lying down "cut the free camera at rest too, so that Chris pivots with the
    // camera as when aiming; I could turn the camera without him"; the game gets no direction there, so it always looked like a stand).
    const bool standing = (action == 0x00 || (pad && (action == 0x07 || action == 0x08))) && !Re6OnGround();
    if (standing && !held) {
        float yaw = 0.0f;
        if (pad) {
            // P+0x2A10 is stale on a pad: from the body when the stand starts, then as the mouse code left it.
            if (!g_freeCamWasFree) g_freeYaw = QuatYaw(p);
            else if (mem::Read(p + 0x2A10, yaw)) g_freeYaw = yaw;
            hooks::HidePadRightX(true);
            g_freeYaw = Wrap(g_freeYaw - kPadTurnSpeed * hooks::PadRightX() * dt);
            mem::Write(p + 0x2A10, g_freeYaw);
        } else if (mem::Read(p + 0x2A10, yaw)) {
            g_freeYaw = yaw;
        }
        SetKeepCameraYaw(false);
        SetFreeCamPatches(true);
        SetPadMouseCode(pad);
        g_freeCamWasFree = true;
        g_aligning = false;
        return;
    }
    SetFreeCamPatches(false);
    hooks::HidePadRightX(false);
    const float target = g_freeYaw;
    const bool moving = action == 0x00 || (action >= 0x02 && action <= 0x06);  // wait, walks, run, back
    // The aim starts where the camera looks (its camera follows the aim yaw P+0x2A24, MODLOG session 14).
    auto aimAtCamera = [&] {
        SetBodyYaw(p, target);
        mem::Write(p + 0x2A10, target);
        WriteAimYaw(p, target);
        SetKeepCameraYaw(false);
        SetPadMouseCode(false);
        g_aligning = false;
    };
    if (g_freeCamWasFree) {
        g_freeCamWasFree = false;
        if (AimAction(action)) {
            aimAtCamera();
            return;
        }
        if (moving && held) {
            g_aligning = true;
            SetKeepCameraYaw(true);
            mem::Write(p + 0x2A10, target);  // in case the game copied the body already
        }
    }
    if (!g_aligning) {
        SetPadMouseCode(false);
        return;
    }
    if (AimAction(action)) {
        aimAtCamera();
        return;
    }
    if (!moving) {  // another action (melee, quick turn...): the game's camera again
        SetKeepCameraYaw(false);
        SetPadMouseCode(false);
        g_aligning = false;
        return;
    }
    const float body = QuatYaw(p), diff = Wrap(target - body), step = kAlignSpeed * dt;
    if (std::fabs(diff) <= step) {
        SetBodyYaw(p, target);
        SetKeepCameraYaw(false);
        SetPadMouseCode(false);
        g_aligning = false;
        return;
    }
    SetBodyYaw(p, body + (diff > 0.0f ? step : -step));
}

// "Déplacement selon la direction (RE6)" (user, 2026-10-24): Chris goes where the direction points from the camera, as
// in RE6 (left = to the screen's left, back = towards the camera), turning to it; the camera stays where the mouse /
// right stick put it, moving or not. While he stands, walks or runs (actions 0x00, 0x02..0x08) and does not aim:
// - camera: the free camera's patches (no resync, no turn mask, on a pad the mouse code and P+0x2A10 for the camera,
//   the right stick's X hidden and turning P+0x2A10) and the mouse code's standing path always taken;
// - the game sees forward only (keyboard: any direction button reads as forward, quick_knife.cpp; pad: the left stick
//   pushed straight up with its tilt, dinput_hook.cpp), so it walks / runs ahead with its own speeds and motions;
// - his body (quaternion +0x40, P+0x1024) turns to the camera's yaw P+0x2A10 + the direction's angle at the slider's
//   speed. An aim starts where the camera looks (as the free camera); the other actions get the game's camera back.
bool g_locoActive = false;                     // render thread: its patches and overrides on
float g_keptCamera = 0.0f;                     // P+0x2A10 as left by the last kept frame (the game's mouse code check)
bool g_keptCameraKnown = false;
// The speeds left to the game (user, 2026-10-24: RE6 sprints like a tank as RE5 runs, RE4 / RE5 strafe walking): 0 walk,
// 1 run, 2 sprint. Chosen from what the player asks for (the trainer's sprint, the run button or the run toggle), not
// from the game's action: a walk left to the game backs off with "back" and back + run is its quick turn, never a run.
std::atomic<bool> g_locoNative[3]{};
bool g_locoAligning = false;  // leaving the RE6 mode: he turns to the camera, which keeps its yaw (as the free camera)
float g_locoAlignTo = 0.0f;
// The quick turn's input turns the camera to where he goes instead, behind him standing (user, 2026-10-24: what RE6
// does in place of the quick turn), at kRecenterSpeed: on the keyboard the game's quick turn key (its request 0x09,
// refused by action_log.cpp, is noted here) and on both back + a real press of run (the run toggle's forced run does
// not count: user, back while it ran turned the camera). His direction in the world is then held while the same
// direction stays held (else "back", now towards the new camera, would turn him round again); released or changed, the
// directions are the camera's again.
constexpr float kRecenterSpeed = 10.0f;  // rad/s: half a turn in about a third of a second
std::atomic<ULONGLONG> g_quickTurnAsked{ 0 };  // GetTickCount64 of the game's last quick turn request (game thread)
bool g_wasRun = false;
bool g_recentering = false, g_latched = false;
float g_recenterTo = 0.0f, g_latchYaw = 0.0f, g_latchForward = 0.0f, g_latchLeft = 0.0f;

bool LocomotionAction(uint32_t action) { return action == 0x00 || (action >= 0x02 && action <= 0x08); }

void SetLocoStandPath(bool on, int who = 0) { g_locoStandPath.Set(who, on); }

void SetLocoCameraKept(bool on, int who = 0) {
    g_locoCamYaw.Set(who, on);
    g_locoCamNoResync.Set(who, on);
}

// The first person's turns as fast as the aim's (user, 2026-11-05: "turning, Chris is not fast enough to catch the
// normal camera: turning too fast I see him from the front; aiming it never happens"). The mouse code (VA 0xB8AD2F..
// 0xB8AFE7): standing it adds the mouse to P+0x2A10, which the camera follows, and the body catches it through the
// turns in place 7 / 8; moving it copies the body into P+0x2A10 and the mouse only steers him. In the first person out
// of the aim, with the keyboard and mouse, in the moves 0x00 / 0x02..0x08: the free camera's patches (no resync, no turn
// in place) and the RE6 locomotion's standing path (the mouse turns P+0x2A10 while moving too), and right after the
// mouse code - its call of VA 0xB6A820 at VA 0xB8AFF1, where its paths and the pad's skip meet, redirected to
// AfterMouseStub - the body takes P+0x2A10 in the same update: his skeleton, the camera and the picture agree.
std::atomic<bool> g_fpTurn{ false };  // set by the render thread while the patches are in
// "Rotation comme en visée" (user, 2026-11-05: "an option so he turns as when aiming in the third person too, the first
// person does it by itself now; ignored with the free camera standing of course"): the same out of the first person,
// standing aside for the free camera standing and the RE6 locomotion (they run the camera and the body themselves).
std::atomic<bool> g_turnLikeAim{ false };
void* g_afterMouseNext = nullptr;     // VA 0xB6A820
mem::Patch* g_afterMouseCall = nullptr;

// The feet's steps when the first person turns him standing (user, 2026-11-05: "aiming he has foot animations when he
// turns, here none: give him his turning steps, more natural when I look down"). The game's turns in place (actions 7 /
// 8) play 0x?09 (left, the yaw growing) / 0x?0A (right) on layer 0 in the held weapon's bank (0x509 / 0x50A with a
// handgun), 2.2 degrees a frame, 81 frames for 178 degrees, their frame following the turn, not the time (recorded,
// research/fp_turns/turn_in_place_layers.txt). Standing (action 0) the leg layer plays them, legs only (MaskLegLayer:
// the other joints' tracks and the root's emptied), the frame moved by the turn / 2.2 (looping before its end), from a
// 3 degree turn on. When the turn stops the layer's weight (+0x14, its blend over the layers below) fades to 0 in
// kTurnFadeSeconds, the motion held where it stopped (user, 2026-11-05: given back at once, the legs "teleported" from
// the middle of a step to the end), then the layer gets its motion back; a new turn brings the weight back up.
constexpr float kTurnDegPerFrame = 2.2f, kTurnLoopFrames = 78.0f, kTurnStartDeg = 3.0f;
constexpr float kTurnFadeSeconds = 0.3f, kTurnRiseSeconds = 0.1f;
uint32_t g_turnMotion = 0, g_turnSavedMotion = 0;
uint16_t g_turnSavedMode = 0;
float g_turnFrame = 0.0f, g_turnPending = 0.0f, g_turnWeight = 0.0f;

void EndTurnSteps(uintptr_t p) {
    g_turnPending = 0.0f;
    if (!g_turnSteps) return;
    g_turnSteps = false;
    uint16_t motion = 0;
    if (p && mem::Read(LayerRecord(p, kLegLayer) + 4, motion) && motion == g_turnMotion)
        SetMotion(p, kLegLayer, g_turnSavedMotion, g_turnWeight > 0.05f ? 8.0f : 0.0f, g_turnSavedMode);
    g_turnWeight = 0.0f;
    if (g_legMotion == g_turnMotion) g_legMotion = 0;
    g_turnMotion = 0;
}

void TurnSteps(uintptr_t p, float turnDeg) {
    uint32_t action = 0;
    uintptr_t clock = 0;
    float dt = 0.0f;
    if (mem::Read(reinterpret_cast<uintptr_t>(mem::Rva(0xDB209C)), clock) && clock) mem::Read(clock + 0x24, dt);
    if (!mem::Read(p + 0x10E0, action) || action != 0x00 || g_moving) {  // standing only (the aim walk owns it moving)
        EndTurnSteps(p);
        return;
    }
    const bool turning = std::fabs(turnDeg) > 0.01f;
    if (!g_turnSteps) {
        if (!turning) {
            g_turnPending = 0.0f;
            return;
        }
        g_turnPending += turnDeg;
        if (std::fabs(g_turnPending) < kTurnStartDeg) return;
        turnDeg = g_turnPending;
        g_turnPending = 0.0f;
    } else if (!turning) {  // stopped: the steps fade out where they are
        g_turnWeight -= dt / kTurnFadeSeconds;
        if (g_turnWeight <= 0.0f) {
            EndTurnSteps(p);
            return;
        }
        mem::Write(LayerRecord(p, kLegLayer) + 0x14, g_turnWeight);
        return;
    }
    // The held weapon's bank and a left-handed player's mirror (layer 0's motion and mode bit 0x100: as the aim walk).
    uint16_t baseMotion = 0, baseMode = 0;
    mem::Read(LayerRecord(p, 0) + 4, baseMotion);
    mem::Read(LayerRecord(p, 0) + 0xA, baseMode);
    if (baseMotion == 0xFFFF) return;
    const uint32_t mirror = baseMode & 0x100;
    const bool left = (turnDeg > 0.0f) != (mirror != 0);
    const uint32_t motion = (baseMotion & 0xFF00u) | (left ? 0x09u : 0x0Au);
    if (!g_turnSteps) {
        uint16_t saved = 0, mode = 0;
        mem::Read(LayerRecord(p, kLegLayer) + 4, saved);
        mem::Read(LayerRecord(p, kLegLayer) + 0xA, mode);
        g_turnSavedMotion = saved;
        g_turnSavedMode = mode;
        g_turnSteps = true;
        g_turnWeight = 1.0f;  // SetMotion's own blend brings it in
    }
    if (motion != g_turnMotion) {
        g_turnMotion = motion;
        g_legMotion = motion;  // MaskLegLayer's
        g_turnFrame = 0.0f;
        SetMotion(p, kLegLayer, motion, 6.0f, 0x40 | mirror);
    }
    g_turnFrame += std::fabs(turnDeg) / kTurnDegPerFrame;
    while (g_turnFrame >= kTurnLoopFrames) g_turnFrame -= kTurnLoopFrames;
    g_turnWeight = std::min(1.0f, g_turnWeight + dt / kTurnRiseSeconds);
    mem::Write(LayerRecord(p, kLegLayer) + 0x14, g_turnWeight);
    mem::Write(LayerRecord(p, kLegLayer) + 0x18, g_turnFrame);
    mem::Write(LayerRecord(p, kLegLayer) + 0x24, 0.0f);  // the turn moves it, not the time
}

void __cdecl AfterMouseCode(uintptr_t p) {
    if (!p || p != actors::Player(0)) return;
    if (!g_fpTurn.load(std::memory_order_relaxed)) {
        if (g_turnSteps) EndTurnSteps(p);
        return;
    }
    float yaw = 0.0f;
    if (!mem::Read(p + 0x2A10, yaw) || yaw != yaw) return;
    const float before = QuatYaw(p);
    SetBodyYaw(p, yaw);
    TurnSteps(p, Wrap(yaw - before) * 57.2957795f);
}

__declspec(naked) void AfterMouseStub() {
    __asm {
        push ecx                    // the player (thiscall of VA 0xB6A820 after)
        push ecx
        call AfterMouseCode
        add esp, 4
        pop ecx
        jmp dword ptr [g_afterMouseNext]
    }
}

bool EnsureAfterMouseHook() {
    if (g_afterMouseCall) return g_afterMouseCall->IsApplied() || g_afterMouseCall->Apply();
    uint8_t* site = mem::Rva(0x78AFF1);
    int32_t rel = 0;
    if (site[0] != 0xE8 || !mem::Read(reinterpret_cast<uintptr_t>(site + 1), rel) || site + 5 + rel != mem::Rva(0x76A820)) {
        LOG("first person turn: unexpected call %s", mem::Hex(site, 5).c_str());
        return false;
    }
    g_afterMouseNext = mem::Rva(0x76A820);
    const int32_t stub = static_cast<int32_t>(reinterpret_cast<uintptr_t>(&AfterMouseStub) - reinterpret_cast<uintptr_t>(site + 5));
    std::vector<uint8_t> original(site, site + 5), patched = { 0xE8 };
    for (int i = 0; i < 4; ++i) patched.push_back(static_cast<uint8_t>(stub >> (8 * i)));
    g_afterMouseCall = new mem::Patch("first person turn: after the mouse code", site, original, patched);
    return g_afterMouseCall->Apply();
}

void ReleaseFirstPersonTurn() {
    if (!g_fpTurn.load(std::memory_order_relaxed)) return;
    g_fpTurn = false;
    SetFreeCamPatches(false);
    SetLocoStandPath(false);
}

void TickFirstPersonTurn() {
    const uintptr_t p = actors::InGame() ? actors::Player(0) : 0;
    uint32_t action = 0;
    const bool view = FirstPersonOn() ? FirstPersonHidesSheath(p)
                                      : g_turnLikeAim.load(std::memory_order_relaxed) && !FreeIdleOn() && !LocoOn();
    const bool want = p && view && actors::OnFoot(p) && !PadInUse(p) && mem::Read(p + 0x10E0, action) &&
                      LocomotionAction(action);
    if (!want) {
        ReleaseFirstPersonTurn();
        return;
    }
    if (g_fpTurn.load(std::memory_order_relaxed) || !EnsureAfterMouseHook()) return;
    mem::Write(p + 0x2A10, QuatYaw(p));  // from where he faces (the aim or another action may have turned him)
    SetFreeCamPatches(true);
    SetLocoStandPath(true);
    g_fpTurn = true;
}

// Melee moves (0x30..0x4D, 0x6F, the Reunion 0xAC / 0xAD, the trainer's carrier 0x81), hit reactions and events: the
// game gave the camera the body's yaw there, behind him and locked (user, 2026-10-24). The action ids are the
// classes of player 1's action objects [P+0x10DC + 4 * id] (read live): 0x85 damage_common (the flinch), 0x86..0x88
// blow_s, 0x89 / 0x8A blow_l, 0x8B / 0x8C knock downs, 0x8D..0x94 chair / fire / flash / sulfate / ice / stunrod,
// 0x95 / 0x96 lie waits, 0x97 / 0x98 getups, 0x99 guard, 0x9A..0x9C boatair / syokei_lie / egg (0x9D.. die), 0xAE
// sulfate_l, 0xAF / 0xB0 Wesker's blow / wall hit; events: 0x84 setEventAct_wait (a grab starts), 0x80000000 a motion
// played by an event (Wesker's grab, the counter QTE: recorded 0x84 -> 0x81 -> 0x80000000 F00 -> 0x86 -> 0x97).
bool MeleeMove(uint32_t action) {
    return (action >= 0x30 && action <= 0x4D) || action == 0x6F || action == 0xAC || action == 0xAD ||
           (action == 0x81 && !RepairReload(action) && !PartnerOrderPlaying(actors::Player(0)));  // an order: as a reload (MouseIgnored)
}
bool HitReaction(uint32_t action) { return (action >= 0x85 && action <= 0x9C) || (action >= 0xAE && action <= 0xB0); }
bool EventAction(uint32_t action) { return action == 0x84 || action == 0x80000000; }

// The actions the camera stays free through (user, 2026-10-24): reload 0x1F, weapon change 0x20 / 0x21, heals 0x5F..0x62,
// the dodges 0x50..0x55 (free dodge keys included), the hit reactions, and the melee moves when the normal camera is
// kept in melee (camera.keep_in_melee; the game's melee camera otherwise).
// The knife put away 0x24 too (user, 2026-11-16: "at the end of the knife counter, the executions and the knife repair the camera goes back
// behind Chris" - logged: the move's end gave the weapon back through knife_ready_end 0x24, not kept, the RE6 mode let go and the game
// set the aim yaw P+0x2A10 to his body's, -19.6 -> -166.7 degrees).
bool KeepCameraAction(uint32_t action, uintptr_t p = 0) {
    return (action >= 0x1F && action <= 0x21) || action == 0x24 || (action >= 0x5F && action <= 0x62) || (action >= 0x50 && action <= 0x55) ||
           RepairReload(action) || (action == 0x81 && PartnerOrderPlaying(p ? p : actors::Player(0))) ||
           HitReaction(action) || EventAction(action) || (MeleeMove(action) && NormalCameraInMelee());
}

void ReleaseLocomotion() {
    SetLocoCameraKept(false);
    g_locoKeeping = false;
    SetFreeCamPatches(false);
    SetLocoStandPath(false);
    SetKeepCameraYaw(false);
    SetPadMouseCode(false);
    hooks::HidePadRightX(false);
    hooks::PadLeftForward(false);
    ForceDirectionForward(false);
    g_locoActive = false;
    g_locoAligning = false;
    g_recentering = g_latched = false;
}

// The speed player 1 asks for: the trainer's sprint, else the run (pad: the real run button or the run toggle - not the
// game's held mask, whose toggle bit depends on the stick, StickRunsForward; keyboard: the run button through the
// query hook, the forced run included), else the walk.
int LocoSpeed(uintptr_t p, bool pad) {
    if (g_sprinting) return 2;
    if (pad) return g_padRunReal.load(std::memory_order_relaxed) || (g_running && g_toggleRun.load(std::memory_order_relaxed)) ? 1 : 0;
    return GameButtonHeld(0x04, Player1Pad()) || GameButtonHeld(0x04, -1) ? 1 : 0;
}

// Through a reload, weapon change, heal or order in the RE6 locomotion's kept camera (user, 2026-11-24: "the actions must not be absolute,
// they must follow what I chose for the walk, the run and the sprint: walking left to the game I must strafe, running in RE6's way I get
// RE6's movement"): the speed he moves at - the sprint, the run during actions (RunAllowed), else the walk - left to the game strafes him
// as the game's own walk does (the mouse / right stick turn him), else RE6's free movement (turned to his way, the camera alone).
bool KeptStrafes(uintptr_t p, uint32_t action) {
    if (!MouseIgnored(action, p)) return false;
    const int speed = RunAllowed(action) ? (g_sprinting ? 2 : 1) : 0;
    return g_locoNative[speed].load(std::memory_order_relaxed);
}

// The pad mask's run toggle bit (game thread): every way while the RE6 locomotion runs Chris itself (its run not left
// to the game) and he walks / runs / stands.
bool Re6RunAnyDirection() {
    const uintptr_t p = actors::Player(0);
    uint32_t action = 0;
    return LocoOn() && !g_locoNative[1].load(std::memory_order_relaxed) && p &&
           mem::Read(p + 0x10E0, action) && LocomotionAction(action);
}

}  // namespace

// wesker_moves.cpp ("Roulade arrière au sol"): player 1's run button really held (user, 2026-10-26: with the run toggle
// on he always got up rolling): the pad's real run bit, the keyboard's key read past the query hook, as the quick turn.
bool Player1RunHeld() {
    const uintptr_t p = actors::InGame() ? actors::Player(0) : 0;
    if (!p) return false;
    return PadInUse(p) ? g_padRunReal.load(std::memory_order_relaxed)
                       : RawButtonHeld(0x04, Player1Pad()) || RawButtonHeld(0x04, -1);
}

namespace {
// A speed left to the game: its own movement, after he turned to the camera if the RE6 mode left them apart.
void TickLocoNative(uintptr_t p, bool pad, float dt) {
    if (g_locoActive) {
        float camera = 0.0f;
        mem::Read(p + 0x2A10, camera);
        LOG("RE6 locomotion: speed %d left to the game (%s)", LocoSpeed(p, pad), pad ? "pad" : "keyboard / mouse");
        ReleaseLocomotion();
        g_locoAlignTo = camera;
        g_locoAligning = std::fabs(Wrap(camera - QuatYaw(p))) > 0.01f;
    }
    if (!g_locoAligning) return;
    SetKeepCameraYaw(true);
    SetPadMouseCode(pad);
    mem::Write(p + 0x2A10, g_locoAlignTo);
    const float body = QuatYaw(p), diff = Wrap(g_locoAlignTo - body), step = kAlignSpeed * dt;
    if (std::fabs(diff) <= step) {
        SetBodyYaw(p, g_locoAlignTo);
        SetKeepCameraYaw(false);
        SetPadMouseCode(false);
        g_locoAligning = false;
        return;
    }
    SetBodyYaw(p, body + (diff > 0.0f ? step : -step));
}

// Player 2 played by a person on this computer (local co-op; user, 2026-11-19: "the camera does not steer Sheva, no RE6 locomotion for
// her"): "Déplacement selon la direction (RE6)" on its own device - the per-player sites for player 2 (who 1: the mouse code's standing
// path, no resync, no turn, the camera kept through reloads / heals / dodges / hits), its direction buttons read as forward on its own
// pad index (quick_knife.cpp ForceDirectionForwardPad) and its body turned to its camera P+0x2A10 + the direction's angle at the slider's
// speed; an aim starts where its camera looks. Its keyboard and mouse: the game's own mouse code turns its camera. The speeds left to the
// game as player 1's (user, 2026-11-19: "Sheva has the RE6 locomotion on the walk though I chose the strafe for the walk"): its sprint
// (its own run toggle's), its run (its run key through the game's query: its run toggle included), else its walk. Not yet: its own pad
// (the XInput filters of dinput_hook.cpp are player 1's, whichever pad the game reads), the quick turn.
struct LocoP2 {
    bool active = false, keeping = false, aligning = false;
    float alignTo = 0.0f;
};
int LocoSpeedP2(uint8_t pad) {
    if (g_p2Run.sprinting) return 2;
    return GameButtonHeld(0x04, pad) ? 1 : 0;
}
LocoP2 g_locoP2;
void ReleaseLocomotionP2() {
    SetLocoCameraKept(false, 1);
    SetFreeCamPatches(false, 1);
    SetLocoStandPath(false, 1);
    SetKeepCameraYaw(false, 1);
    SetPadMouseCode(false, 1);
    ForceDirectionForwardPad(-1);
    g_locoP2 = {};
}
void TickRe6LocomotionP2() {
    static LARGE_INTEGER last{};
    LARGE_INTEGER now{}, freq{};
    QueryPerformanceCounter(&now);
    QueryPerformanceFrequency(&freq);
    float dt = last.QuadPart ? static_cast<float>(now.QuadPart - last.QuadPart) / static_cast<float>(freq.QuadPart) : 0.0f;
    last = now;
    if (dt > 0.1f) dt = 0.1f;
    LocoP2& s = g_locoP2;
    // Player 1's first person does not set it aside (its own camera).
    const uintptr_t p = g_locoOn.load(std::memory_order_relaxed) && actors::InGame() && Player2Local() ? actors::Player(1) : 0;
    uint32_t action = 0;
    uint8_t pad = 0;
    if (!p || !mem::Read(p + 0x10E0, action) || !mem::Read(p + 0x2D9C, pad) || pad > 3 || PadInUse(p) || !actors::OnFoot(p)) {
        if (s.active || s.keeping || s.aligning) {
            LOG("RE6 locomotion, player 2: off");
            ReleaseLocomotionP2();
        }
        return;
    }
    // Its inventory open (as player 1's; user, 2026-11-20: "in Sheva's inventory a left click closes it, I cannot move my items"): its
    // directions and mouse are the inventory's, the RE6 mode takes it again once it closes.
    if (PlayerInventoryOpen(1)) {
        if (s.active || s.keeping || s.aligning) {
            LOG("RE6 locomotion, player 2: inventory open, its inputs left to it");
            ReleaseLocomotionP2();
        }
        return;
    }
    if (KeepCameraAction(action, p) && (s.active || s.keeping)) {
        if (!s.keeping) LOG("RE6 locomotion, player 2: camera kept through action %X", action);
        ForceDirectionForwardPad(-1);
        SetKeepCameraYaw(false, 1);
        SetFreeCamPatches(true, 1);
        SetLocoStandPath(true, 1);
        SetLocoCameraKept(true, 1);
        s.active = false;
        s.keeping = true;
        return;
    }
    if (!LocomotionAction(action) || AimAction(action)) {
        if ((s.active || s.keeping) && AimAction(action)) {  // the aim starts where its camera looks
            float camera = 0.0f;
            if (mem::Read(p + 0x2A10, camera)) {
                SetBodyYaw(p, camera);
                WriteAimYaw(p, camera);
            }
        }
        if (s.active || s.keeping || s.aligning) ReleaseLocomotionP2();
        return;
    }
    const float forward = (RawButtonHeld(0x00, pad) ? 1.0f : 0.0f) - (RawButtonHeld(0x01, pad) ? 1.0f : 0.0f);
    const float left = (RawButtonHeld(0x02, pad) ? 1.0f : 0.0f) - (RawButtonHeld(0x03, pad) ? 1.0f : 0.0f);
    const bool held = forward != 0.0f || left != 0.0f;
    float camera = 0.0f;
    if (!mem::Read(p + 0x2A10, camera)) return;
    // A speed left to the game: its own movement, after it turned to its camera if the RE6 mode left them apart (TickLocoNative).
    if (held && g_locoNative[LocoSpeedP2(pad)].load(std::memory_order_relaxed)) {
        if (s.active || s.keeping) {
            LOG("RE6 locomotion, player 2: speed %d left to the game", LocoSpeedP2(pad));
            ReleaseLocomotionP2();
            s.alignTo = camera;
            s.aligning = std::fabs(Wrap(camera - QuatYaw(p))) > 0.01f;
        }
        if (!s.aligning) return;
        SetKeepCameraYaw(true, 1);
        mem::Write(p + 0x2A10, s.alignTo);
        const float body = QuatYaw(p), diff = Wrap(s.alignTo - body), step = kAlignSpeed * dt;
        if (std::fabs(diff) <= step) {
            SetBodyYaw(p, s.alignTo);
            SetKeepCameraYaw(false, 1);
            s.aligning = false;
            return;
        }
        SetBodyYaw(p, body + (diff > 0.0f ? step : -step));
        return;
    }
    s.aligning = false;
    SetKeepCameraYaw(false, 1);
    SetLocoCameraKept(false, 1);
    s.keeping = false;
    SetFreeCamPatches(true, 1);
    SetLocoStandPath(true, 1);
    ForceDirectionForwardPad(pad);
    if (!s.active) LOG("RE6 locomotion, player 2: on (action %X, keyboard / mouse, its pad index %u)", action, pad);
    s.active = true;
    if (!held) return;  // standing: the camera alone turns
    const float target = Wrap(camera + std::atan2(left, forward));
    const float body = QuatYaw(p), diff = Wrap(target - body);
    const float step = g_locoTurnSpeed.load(std::memory_order_relaxed) * 0.0174533f * dt;
    SetBodyYaw(p, std::fabs(diff) <= step ? target : body + (diff > 0.0f ? step : -step));
}

void TickRe6Locomotion() {
    static LARGE_INTEGER last{};
    LARGE_INTEGER now{}, freq{};
    QueryPerformanceCounter(&now);
    QueryPerformanceFrequency(&freq);
    float dt = last.QuadPart ? static_cast<float>(now.QuadPart - last.QuadPart) / static_cast<float>(freq.QuadPart) : 0.0f;
    last = now;
    if (dt > 0.1f) dt = 0.1f;
    dt *= Player1TimeSpeed();
    const uintptr_t p = actors::InGame() ? actors::Player(0) : 0;
    uint32_t action = 0;
    // The mouse's raw counts since the last frame: TickMouseTurn takes them when the walk during actions is on.
    long mouseDx = 0;
    if (g_walkOn) {
        mouseDx = g_cameraDx;
        g_cameraDx = 0;
    } else if (!g_boatCamera) {  // TickBoatCamera's while driving the airboat
        mouseDx = hooks::TakeRawMouseX();
    }
    if (!p || !mem::Read(p + 0x10E0, action)) {
        ReleaseLocomotion();
        return;
    }
    // Never aboard a vehicle (user, 2026-11-20, the truck of chapter 2-3: "the QTEs do not seem to work, I cannot dodge" - the RE6 mode
    // kept the camera through the truck's QTE action 0x80000000, its camera / mouse patches applied there).
    if (!actors::OnFoot(p)) {
        if (g_locoActive || g_locoAligning || g_locoKeeping) {
            LOG("RE6 locomotion: aboard a vehicle, off");
            ReleaseLocomotion();
        }
        return;
    }
    // An RE6 quick shot holding him (user, 2026-11-10: the shotgun's shot played again while he walked through it: logged, the walk 2
    // started through the RE6 mode): the RE6 mode stands aside meanwhile.
    if (QuickShotHoldsPlayer()) {
        if (g_locoActive || g_locoAligning || g_locoKeeping) ReleaseLocomotion();
        return;
    }
    // The inventory open (user, 2026-11-06: running with the run toggle on a pad, the left stick turned Chris instead of
    // moving the grid's cursor - the stick shown straight forward to the game, his turn made here): the sticks are the
    // inventory's, the RE6 mode takes him again once it closes.
    if (Player1InventoryOpen()) {
        if (g_locoActive || g_locoAligning || g_locoKeeping) {
            LOG("RE6 locomotion: inventory open, sticks left to it");
            ReleaseLocomotion();
        }
        return;
    }
    const bool pad = PadInUse(p);
    // A reload, weapon change, heal or dodge from the RE6 mode: the camera stays where it looks, his directions are
    // the game's again (the walk during actions strafes) and his turning there keeps the camera's offset.
    // The rocket catch (rocket_catch.cpp) also when it starts from the aim, which is not the RE6 mode (the knife parry's
    // key aims; user, 2026-10-25: the camera turned in the catch "depending on the times"), and the knife slash that
    // sends a rocket back (the knife aim's attack 0x27; user: the camera locked during it).
    const bool rocketSlash = RocketSlashPlaying();
    // A trainer move (carrier 0x81) from the aim too (user, 2026-11-16: the knife parry of a plaga's bite, from the knife aim: "the camera is
    // locked during the parry, I cannot move it any more, as we had with some of Wesker's actions").
    const bool trainerMove = action == 0x81 && KeepCameraAction(action);
    // A reload, weapon change, heal or the knife's repair begun in the aim (the gun's, the knife's or the sheath's), the aim let go of
    // during it: the RE6 mode's kept camera and free movement from then on, as for one begun out of the aim (user, 2026-11-24: "if I start
    // reloading while aiming and let go of the aim, I stay stuck in an aim movement until the animation ends").
    const bool aimHeld = Player1AimHeld(true);
    const bool aimLetGo = !g_locoActive && !g_locoKeeping && MouseIgnored(action) && !aimHeld;
    if (aimLetGo) LOG("RE6 locomotion: the aim let go of during action %X: its free movement", action);
    // The other way (user, 2026-11-24: "now the strafe is not given back if I aim during the reload"): one begun out of the aim (the RE6
    // mode's kept camera), the aim taken during it: the aim's strafe from then on (the RE6 mode let go of; the aim let go of again, back).
    if (g_locoKeeping && MouseIgnored(action) && aimHeld) {
        LOG("RE6 locomotion: the aim taken during action %X: its strafe", action);
        ReleaseLocomotion();
        return;
    }
    if ((KeepCameraAction(action) || rocketSlash) &&
        (g_locoActive || g_locoKeeping || RocketCatchPlaying() || rocketSlash || trainerMove || aimLetGo)) {
        if (!g_locoKeeping) LOG("RE6 locomotion: camera kept through action %X", action);
        ForceDirectionForward(false);
        hooks::PadLeftForward(false);
        // Melee and hit reactions: the right stick turns the camera alone (the game's mouse code turns P+0x2A10 with
        // the mouse there); reloads, weapon changes and heals turn him with it (TickPadIgnoredTurn / TickMouseTurn).
        const bool cameraAlone = MeleeMove(action) || HitReaction(action) || EventAction(action) || rocketSlash;
        hooks::HidePadRightX(pad && cameraAlone);
        if (pad && cameraAlone) {
            float camera = 0.0f;
            if (!g_locoKeeping && !g_locoActive) camera = QuatYaw(p);
            else mem::Read(p + 0x2A10, camera);
            mem::Write(p + 0x2A10, Wrap(camera - kPadTurnSpeed * hooks::PadRightX() * dt));
        } else if (cameraAlone) {
            // Hit reactions and events skip the game's mouse code (user: the camera went up / down, not sideways):
            // the mouse turns P+0x2A10 here at the game's ratio, unless the game moved it since the last frame (its
            // mouse code ran: melee moves).
            float camera = 0.0f;
            if (mem::Read(p + 0x2A10, camera)) {
                if (g_keptCameraKnown && camera == g_keptCamera && mouseDx) {
                    camera = Wrap(camera + TurnPerCount() * static_cast<float>(mouseDx));
                    mem::Write(p + 0x2A10, camera);
                }
                g_keptCamera = camera;
                g_keptCameraKnown = true;
            }
        }
        SetKeepCameraYaw(false);
        SetFreeCamPatches(true);
        SetLocoStandPath(true);
        SetPadMouseCode(pad);
        SetLocoCameraKept(true);
        g_locoActive = false;
        g_locoKeeping = true;
        return;
    }
    g_keptCameraKnown = false;
    // Not on RE6's ground either (user, 2026-11-10: with an ammunition box he did not aim, so the RE6 locomotion pivoted him lying down).
    if (!LocomotionAction(action) || AimAction(action) || Re6OnGround()) {
        if ((g_locoActive || g_locoAligning || g_locoKeeping) && AimAction(action)) {  // the aim starts where the camera looks
            float camera = 0.0f;
            if (mem::Read(p + 0x2A10, camera)) {
                SetBodyYaw(p, camera);
                WriteAimYaw(p, camera);
            }
        }
        if (g_locoActive || g_locoAligning || g_locoKeeping) ReleaseLocomotion();
        return;
    }
    float forward = 0.0f, left = 0.0f;
    Player1Direction(forward, left);
    const bool held = forward != 0.0f || left != 0.0f;
    if (held && g_locoNative[LocoSpeed(p, pad)].load(std::memory_order_relaxed)) {
        TickLocoNative(p, pad, dt);
        return;
    }
    if (g_locoAligning) {  // back to the RE6 mode before he faced the camera
        SetKeepCameraYaw(false);
        g_locoAligning = false;
    }
    float camera = 0.0f;
    if (!mem::Read(p + 0x2A10, camera)) return;
    if (pad) {
        // P+0x2A10 is stale on a pad until the mouse code runs there: from the body when it starts.
        if ((!g_locoActive && !g_locoKeeping) || !g_freeCamPadMouse.On(0)) camera = QuatYaw(p);
        hooks::HidePadRightX(true);
        camera = Wrap(camera - kPadTurnSpeed * hooks::PadRightX() * dt);
        mem::Write(p + 0x2A10, camera);
    }
    SetKeepCameraYaw(false);
    SetLocoCameraKept(false);
    g_locoKeeping = false;
    SetFreeCamPatches(true);
    SetLocoStandPath(true);
    SetPadMouseCode(pad);
    ForceDirectionForward(true);
    hooks::PadLeftForward(true);
    if (!g_locoActive) LOG("RE6 locomotion: on (action %X, %s)", action, pad ? "pad" : "keyboard / mouse");
    g_locoActive = true;
    // The quick turn's input: the camera turns to his direction (held meanwhile), or behind him standing.
    // Back + a real press of run on both (user, 2026-10-24: the keyboard too, besides its key); the keyboard's run key
    // read past the query hook, so the run toggle's forced run does not count.
    const bool runPressed = pad ? g_padRunReal.load(std::memory_order_relaxed)
                                : RawButtonHeld(0x04, Player1Pad()) || RawButtonHeld(0x04, -1);
    const bool backRun = runPressed && !g_wasRun && held && forward < -0.7f && std::fabs(left) < 0.7f;
    g_wasRun = runPressed;
    if (backRun) g_runPressQuickTurn = true;  // this press does not stop the run toggle
    const ULONGLONG asked = g_quickTurnAsked.exchange(0);
    const bool keyQuickTurn = !pad && asked && GetTickCount64() - asked < 250;
    if (backRun || keyQuickTurn) {
        if (held) {
            g_recenterTo = g_latchYaw = Wrap(camera + std::atan2(left, forward));
            g_latchForward = forward;
            g_latchLeft = left;
            g_latched = true;
        } else {
            g_recenterTo = QuatYaw(p);
            g_latched = false;
        }
        g_recentering = true;
        LOG("RE6 locomotion: quick turn input (%s), the camera turns %s", backRun ? "back + run" : "quick turn key",
            held ? "to his direction" : "behind him");
    }
    if (g_latched && (!held || forward * g_latchForward + left * g_latchLeft <
                                   0.9f * std::hypot(forward, left) * std::hypot(g_latchForward, g_latchLeft))) {
        g_latched = false;
        LOG("RE6 locomotion: direction latch released (held %d, forward %.2f, left %.2f)", held, forward, left);
    }
    if (g_recentering) {
        const float diff = Wrap(g_recenterTo - camera), turn = kRecenterSpeed * dt;
        if (std::fabs(diff) <= turn) {
            camera = g_recenterTo;
            g_recentering = false;
        } else {
            camera = Wrap(camera + (diff > 0.0f ? turn : -turn));
        }
        mem::Write(p + 0x2A10, camera);
    }
    if (!held) return;  // standing: the camera alone turns
    const float target = g_latched ? g_latchYaw : Wrap(camera + std::atan2(left, forward));
    const float body = QuatYaw(p), diff = Wrap(target - body);
    const float step = g_locoTurnSpeed.load(std::memory_order_relaxed) * 0.0174533f * dt;
    SetBodyYaw(p, std::fabs(diff) <= step ? target : body + (diff > 0.0f ? step : -step));
}
}  // namespace

// action_log.cpp: no quick turn at all while the RE6 locomotion is on (user, 2026-10-24: RE6 has none, the speeds left
// to the game included); turn_180 0x09 is refused.
bool Re6LocomotionOn() { return LocoOn(); }
// action_log.cpp: the game asked for a quick turn (refused): its input turns the camera in the RE6 mode.
void Re6QuickTurnAsked() {
    const ULONGLONG now = GetTickCount64();
    g_quickTurnAsked.store(now ? now : 1, std::memory_order_relaxed);
}

namespace {
// Aim sensitivity (user, 2026-10-24: faster than the game allows, one slider for the mouse, one for the pad). Game
// parameters [RVA 0xDB27B4]: +0x450 (0.001) multiplies the mouse's movement (mouse turn VA 0xB8AD79, the aim at VA
// 0xB8BAB8 / 0xB8BEFE / 0xB8C073): scaled while aiming only (gun or knife); +0x2D0 / +0x2D4 (57.9 each) are the pad
// aim's horizontal / vertical speeds (VA 0xB87802, multiplied by the stick and the frame time at VA 0xB87904 /
// 0xB8790F; measured 74 degrees / s at full tilt): scaled while aiming too. The game's own values are kept as the base
// and given back; a value the game sets itself (options) becomes the new base.
struct ScaledParam {
    uint32_t offset;
    float base = 0.0f, written = 0.0f;
    bool known = false;
};
ScaledParam g_mouseSens{ 0x450 }, g_padAimYaw{ 0x2D0 }, g_padAimPitch{ 0x2D4 };
std::atomic<bool> g_mouseSensOn{ false }, g_padSensOn{ false };
std::atomic<float> g_mouseSensFactor{ 1.5f }, g_padSensFactor{ 1.5f };

uintptr_t GameParams() {
    uintptr_t params = 0;
    return mem::Read(reinterpret_cast<uintptr_t>(mem::Rva(0xDB27B4)), params) ? params : 0;
}

void ScaleParam(ScaledParam& param, float factor) {
    const uintptr_t params = GameParams();
    float current = 0.0f;
    if (!params || !mem::Read(params + param.offset, current)) return;
    if (!param.known || (current != param.written && current != param.base)) {
        param.base = current;
        param.known = true;
    }
    const float value = param.base * factor;
    if (current != value) mem::Write(params + param.offset, value);
    param.written = value;
}

void RestoreParam(ScaledParam& param) {
    const uintptr_t params = GameParams();
    float current = 0.0f;
    if (param.known && params && mem::Read(params + param.offset, current) && current == param.written)
        mem::Write(params + param.offset, param.base);
    param.known = false;
}

void TickAimSensitivity() {
    if (!actors::InGame()) return;
    const uintptr_t p = actors::Player(0);
    uint32_t action = 0;
    const bool aiming = p && mem::Read(p + 0x10E0, action) && AimAction(action);
    if (g_mouseSensOn.load(std::memory_order_relaxed))
        ScaleParam(g_mouseSens, aiming ? g_mouseSensFactor.load(std::memory_order_relaxed) : 1.0f);
    if (g_padSensOn.load(std::memory_order_relaxed)) {
        // Pad only: the mouse aim reads them too (VA 0xCAEF34, times the frame time) and doubled they made it diverge
        // (user, 2026-10-24: Chris spun every way aiming with the mouse; recorded the turn growing x1.6 every 80 ms).
        const float factor = aiming && PadInUse(p) ? g_padSensFactor.load(std::memory_order_relaxed) : 1.0f;
        ScaleParam(g_padAimYaw, factor);
        ScaleParam(g_padAimPitch, factor);
    }
}
}  // namespace

// ---- Player 2's walk during actions (local co-op; user, 2026-11-20: "Sheva cannot move while aiming or doing actions") ----------------------
// "Marcher pendant les actions", "Courir pendant les actions" and "Courir aussi en visant" for a person playing player 2 on this computer, as
// player 1's (TickAimWalk) on its own state: its leg layer 7 plays the walk / back walk / side steps / run of its weapon list (mirrored for a
// left-handed character) and RE4 Remake's diagonals with "Diagonales de marche (RE4 Remake)" (re4r_crouch.lmt 13-16 in its own lists),
// masked to its legs (its hips too when the action leaves the game's leg layers 3-5 empty), the game's own requests there kept to be given
// back (the SetMotion hook), the direction on its own device (Player2Direction), the step in its own update (AfterMaskBuild's player 2 branch),
// the mouse turning it where the game ignores the mouse (reload, weapon change, heal) while the mouse is its own; running with its own run key
// or run toggle. Not for player 2 yet: RE6's low ready, the moves' carrier 0x81.
namespace {
struct LegSet {
    uintptr_t of = 0;
    std::vector<uint8_t> leg, ground;
};
bool LegJointsOf(uintptr_t p, LegSet& s) {
    uintptr_t joints = 0;
    uint32_t count = 0;
    if (!mem::Read(p + 0x318, joints) || !joints || !mem::Read(p + 0x314, count) || count == 0 || count > 255) return false;
    if (s.of == joints && s.leg.size() == count) return true;
    std::vector<uint8_t> parent(count), id(count);
    for (uint32_t i = 0; i < count; ++i)
        if (!mem::Read(joints + i * 0x90 + 5, parent[i]) || !mem::Read(joints + i * 0x90 + 7, id[i])) return false;
    s.leg.assign(count, 0);
    s.ground.assign(count, 0);
    for (uint32_t i = 0; i < count; ++i)
        for (uint32_t j = i, guard = 0; j < count && guard < 64; j = parent[j], ++guard)
            if (id[j] == kLowerPelvisId) {
                s.leg[i] = 1;
                break;
            }
    for (uint32_t i = 0; i < count; ++i) s.ground[i] = s.leg[i] || id[i] == 0;
    s.of = joints;
    return true;
}
struct WalkP2 {
    bool moving = false, walkLegs = false, walkHips = false;
    bool diag = false;  // the layer holds the walk diagonal out of the actions (TickWalkDiagonalsP2)
    uint32_t legMotion = 0, legMirror = 0, savedMotion = 0;
    uint16_t savedMode = 0;
    LARGE_INTEGER last{};
    LocoPhase loco, end;
    LegSet legs;
};
WalkP2 g_w2;
std::atomic<float> g_w2Vx{ 0.0f }, g_w2Vz{ 0.0f };
std::atomic<ULONGLONG> g_w2VelocityTick{ 0 }, g_w2GameStepTick{ 0 };
std::atomic<uintptr_t> g_w2Player{ 0 };

void StopWalkVelocityP2() {
    g_w2Vx = 0.0f;
    g_w2Vz = 0.0f;
    g_w2VelocityTick = GetTickCount64();
}

void RestoreLegLayerP2(uintptr_t p) {
    WalkP2& w = g_w2;
    StopWalkVelocityP2();
    if (!w.moving) return;
    uint16_t motion = 0;
    float frame = 0.0f;
    if (p && w.walkLegs && mem::Read(LayerRecord(p, kLegLayer) + 4, motion) && motion == (w.legMotion & 0xFFFF) &&
        mem::Read(LayerRecord(p, kLegLayer) + 0x18, frame)) {
        w.end.motion = motion;
        w.end.frame = frame;
        w.end.tick = GetTickCount64();
    }
    w.moving = w.walkLegs = w.walkHips = w.diag = false;
    if (p && mem::Read(LayerRecord(p, kLegLayer) + 4, motion) && motion == (w.legMotion & 0xFFFF))
        SetMotion(p, kLegLayer, w.savedMotion, 10.0f, w.savedMode);
    w.legMotion = 0;
}

bool RunAllowedP2(uintptr_t p, uint32_t action, uint8_t pad) {
    const bool aiming = AimAction(action) || RawButtonHeld(0x0C, pad) || RawButtonHeld(0x0D, pad);
    if (aiming ? !g_aimRun.load(std::memory_order_relaxed) : !g_actionRun.load(std::memory_order_relaxed)) return false;
    if (g_p2Running.load(std::memory_order_relaxed)) return true;  // its run toggle
    return PadInUse(p) ? g_p2PadRunReal.load(std::memory_order_relaxed) : RawButtonHeld(0x04, pad);
}

// KeptStrafes for player 2 (a person here): its own run and sprint.
bool KeptStrafesP2(uintptr_t p, uint32_t action) {
    uint8_t pad = 0;
    if (!p || !MouseIgnored(action, p) || !mem::Read(p + 0x2D9C, pad) || pad > 3) return false;
    const int speed = RunAllowedP2(p, action, pad) ? (g_p2Run.sprinting ? 2 : 1) : 0;
    return g_locoNative[speed].load(std::memory_order_relaxed);
}

// The mouse where the game ignores it (reload, weapon change, heal), while the mouse is player 2's: its body and aim yaw turned (its camera
// alone in its RE6 mode), at player 1's learned ratio.
void TickMouseTurnP2(uintptr_t p, uint32_t action) {
    const long dx = hooks::TakeRawMouseXPlayer2();
    if (!dx || (action == 0x81 ? !PartnerOrderPlaying(p) : !MouseIgnored(action, p))) return;
    const float delta = TurnPerCount() * static_cast<float>(dx);
    if (g_locoP2.keeping && !KeptStrafesP2(p, action)) {
        float camera = 0.0f;
        if (mem::Read(p + 0x2A10, camera)) mem::Write(p + 0x2A10, Wrap(camera + delta));
        return;
    }
    SetYaw(p, Wrap(QuatYaw(p) + delta));
    float aimYaw = 0.0f;
    if (mem::Read(p + 0x2A24, aimYaw)) mem::Write(p + 0x2A24, Wrap(aimYaw + delta));
}

void TickAimWalkP2() {
    WalkP2& w = g_w2;
    LARGE_INTEGER now{}, freq{};
    QueryPerformanceCounter(&now);
    QueryPerformanceFrequency(&freq);
    float dt = w.last.QuadPart ? static_cast<float>(now.QuadPart - w.last.QuadPart) / static_cast<float>(freq.QuadPart) : 0.0f;
    w.last = now;
    if (dt > 0.1f) dt = 0.1f;
    dt *= WorldTimeSpeed();
    const uintptr_t p = actors::InGame() && Player2Local() ? actors::Player(1) : 0;
    uint32_t action = 0;
    uint8_t pad = 0;
    if (!p || !actors::OnFoot(p) || !mem::Read(p + 0x10E0, action) || !mem::Read(p + 0x2D9C, pad) || pad > 3) {
        RestoreLegLayerP2(p);
        return;
    }
    TickMouseTurnP2(p, action);
    // Its walk / run's step, for the legs taking over at the next action: every walk (user, 2026-11-20: "Sheva's legs freeze at a weapon
    // switch, the bug Chris had before its fix"; recorded, research/legs_bug/rec_p2_switch2.txt: her native strafe walks back 0x07 and
    // sideways 0x0C / 0x0D started the legs again from frame 0 at the switch, and her walk again from 0 after it - player 1's RE6 mode
    // walks forward only).
    const auto walkSlot = [](uint32_t m) { const uint32_t s = m & 0xFF; return (s >= 0x01 && s <= 0x07) || s == 0x0C || s == 0x0D; };
    if (LocomotionAction(action)) {
        uint16_t m = 0;
        float frame = 0.0f;
        if (mem::Read(LayerRecord(p, 0) + 4, m) && mem::Read(LayerRecord(p, 0) + 0x18, frame) && walkSlot(m)) {
            w.loco.motion = m;
            w.loco.frame = frame;
            w.loco.tick = GetTickCount64();
        }
    }
    if (action == 0x81 ? !PartnerOrderPlaying(p) : !WalkAction(action, p)) {  // 0x81: player 1's moves, its orders only
        if (!w.diag) RestoreLegLayerP2(p);  // the walk diagonal's own (TickWalkDiagonalsP2)
        return;
    }
    w.diag = false;
    float f = 0.0f, r = 0.0f;  // forward, left
    Player2Direction(f, r);
    if (f == 0.0f && r == 0.0f) {
        RestoreLegLayerP2(p);
        return;
    }
    // Relative to its body on the keyboard (the mouse turns it), to its camera on a pad and in its RE6 mode's kept camera.
    float yaw = QuatYaw(p), base = yaw, camera = 0.0f;
    if ((PadInUse(p) || g_locoP2.keeping) && mem::Read(p + 0x2A10, camera)) base = camera;
    const float len = std::sqrt(f * f + r * r);
    const float mx = (std::sin(base) * f + std::cos(base) * r) / len, mz = (std::cos(base) * f - std::sin(base) * r) / len;
    const bool facesWay = g_locoP2.keeping && MouseIgnored(action, p) && !KeptStrafesP2(p, action);
    if (facesWay) {
        const float want = std::atan2(mx, mz), diff = Wrap(want - yaw);
        const float turn = g_locoTurnSpeed.load(std::memory_order_relaxed) * 0.0174533f * dt;
        yaw = std::fabs(diff) <= turn ? want : Wrap(yaw + (diff > 0.0f ? turn : -turn));
        SetBodyYaw(p, yaw);
    }
    float fr = mx * std::sin(yaw) + mz * std::cos(yaw), rr = mx * std::cos(yaw) - mz * std::sin(yaw);
    if (facesWay) fr = 1.0f, rr = 0.0f;
    const bool frontBack = std::fabs(fr) >= 0.5f * std::fabs(rr);
    int16_t health = 0;
    float dyingLeft = 0.0f;
    const bool dying = mem::Read(p + 0x1364, health) && health == 1 && mem::Read(p + 0x1BAC, dyingLeft) && dyingLeft > 0.0f;
    const bool running = fr > 0.0f && frontBack && !dying && RunAllowedP2(p, action, pad);
    uint16_t baseMode = 0, baseMotion = 0;
    mem::Read(LayerRecord(p, 0) + 0xA, baseMode);
    mem::Read(LayerRecord(p, 0) + 4, baseMotion);
    const uint32_t mirror = baseMode & 0x100;
    const bool towardsLeft = mirror ? rr <= 0.0f : rr > 0.0f;
    const uint32_t bank = (baseMotion >> 8) == 2 ? 0x200u : 0x500u;
    uint32_t motion = bank | ((running ? kRun : frontBack ? (fr < 0.0f ? kWalkBack : kWalk) : (towardsLeft ? kWalkLeft : kWalkRight)) & 0xFF);
    if (!running && Re4rWalkDiagonalsOn()) {  // RE4 Remake's diagonals (its own copy of re4r_crouch.lmt)
        const float side = mirror ? -rr : rr;
        const float angle = std::atan2(side, fr) * 57.2958f;
        const int sector = static_cast<int>(std::floor((angle + 22.5f) / 45.0f)) & 7;
        static constexpr int kDiag[8] = { 0, 13, 0, 16, 0, 14, 0, 15 };
        if (kDiag[sector])
            if (const uint32_t diag = Re4rCrouchMotionP2(static_cast<uint16_t>(kDiag[sector]))) motion = diag;
    }
    const uintptr_t legs = LayerRecord(p, kLegLayer);
    float legStart = 0.0f;
    if (!w.moving) {
        uint16_t saved = 0, mode = 0;
        mem::Read(legs + 4, saved);
        mem::Read(legs + 0xA, mode);
        w.savedMotion = saved;
        w.savedMode = mode;
        w.moving = true;
        if (w.loco.motion && (w.loco.motion & 0xFF) == (motion & 0xFF) && GetTickCount64() - w.loco.tick < 400)
            legStart = w.loco.frame + static_cast<float>(GetTickCount64() - w.loco.tick) * 0.06f;
    }
    uint16_t current = 0, layerMode = 0;
    mem::Read(legs + 4, current);
    if (w.legMotion && current != (w.legMotion & 0xFFFF)) {  // the game put its own there: given back at the end
        mem::Read(legs + 0xA, layerMode);
        w.savedMotion = current;
        w.savedMode = layerMode;
        w.legMotion = 0;
    }
    bool empty = true;
    for (int n = 3; n <= 5 && empty; ++n) {
        uint16_t m = 0;
        empty = mem::Read(LayerRecord(p, n) + 4, m) && m == 0xFFFF;
    }
    if (empty != w.walkHips && w.legMotion) {
        uint16_t m = 0;
        if (mem::Read(legs + 4, m) && m == (w.legMotion & 0xFFFF)) mem::Read(legs + 0x18, legStart);
        w.legMotion = 0;
    }
    w.walkHips = empty;
    if (w.legMotion != motion || w.legMirror != mirror) {
        w.legMotion = motion;
        w.legMirror = mirror;
        SetMotion(p, kLegLayer, motion, legStart > 0.0f ? 0.0f : 10.0f, 0x40 | mirror, legStart);
        w.walkLegs = true;
    }
    MaskLegLayerP2(p);
    {
        uint16_t m = 0;
        float legFrame = 0.0f;
        if (mem::Read(legs + 4, m) && m == (w.legMotion & 0xFFFF) && mem::Read(legs + 0x18, legFrame)) {
            w.end.motion = m;
            w.end.frame = legFrame;
            w.end.tick = GetTickCount64();
        }
    }
    if (g_nativeWalk.load(std::memory_order_relaxed)) {  // the game moves it by the legs' motion
        mem::Write(legs + 0x24, dying ? 0.5f : 1.0f);
        StopWalkVelocityP2();
        return;
    }
    mem::Write(legs + 0x24, 1.0f);
    const float speed = (running ? g_runSpeed : g_speed).load(std::memory_order_relaxed) * std::min(len, 1.0f) * (dying ? 0.5f : 1.0f);
    const ULONGLONG stepTick = g_w2GameStepTick.load(std::memory_order_relaxed);
    if (stepTick && GetTickCount64() - stepTick < 200) {  // its own update moves it (AimWalkGameStepP2)
        g_w2Vx = mx * speed * WorldTimeSpeed();
        g_w2Vz = mz * speed * WorldTimeSpeed();
        g_w2Player = p;
        g_w2VelocityTick = GetTickCount64();
        return;
    }
    float pos[3]{};
    if (!mem::SafeRead(reinterpret_cast<void*>(p + 0x30), pos, sizeof(pos))) return;
    pos[0] += mx * speed * dt;
    pos[2] += mz * speed * dt;
    mem::SafeWrite(reinterpret_cast<void*>(p + 0x30), pos, sizeof(pos));
}
// "Diagonales de marche (RE4 Remake)" out of the actions for player 2 (user, 2026-11-20: "the diagonals while aiming yes, while walking
// normally no"): as player 1's (wesker_moves.cpp TickCrouchWalk), walking (actions 0x02-0x06, not sprinting) diagonally to its body, Leon's
// standing diagonal (re4r_crouch.lmt 13-16 in its own lists) on its leg layer for the hips and legs, without a root of its own (the game's
// walk moves it), steadied (a change taken once it held 120 ms, a diagonal kept 200 ms at least).
void TickWalkDiagonalsP2() {
    WalkP2& w = g_w2;
    static int shown = 0, pending = 0;
    static ULONGLONG pendingSince = 0, shownSince = 0;
    const uintptr_t p = actors::InGame() && Player2Local() ? actors::Player(1) : 0;
    uint32_t action = 0;
    const bool walking = p && Re4rWalkDiagonalsOn() && actors::OnFoot(p) && mem::Read(p + 0x10E0, action) && action >= 0x02 &&
                         action <= 0x06 && !g_p2Run.sprinting;
    int raw = 0;
    if (walking) {
        float f = 0.0f, l = 0.0f;
        Player2Direction(f, l);
        float camera = 0.0f;
        if (PadInUse(p) && mem::Read(p + 0x2A10, camera)) {  // the stick is the camera's: into its body's frame
            const float body = QuatYaw(p), mx = std::sin(camera) * f + std::cos(camera) * l, mz = std::cos(camera) * f - std::sin(camera) * l;
            f = mx * std::sin(body) + mz * std::cos(body);
            l = mx * std::cos(body) - mz * std::sin(body);
        }
        uint16_t baseMode = 0;
        mem::Read(LayerRecord(p, 0) + 0xA, baseMode);
        if (baseMode & 0x100) l = -l;  // its legs mirrored
        if (std::fabs(f) > 0.3f || std::fabs(l) > 0.3f) {
            const int sector = static_cast<int>(std::floor((std::atan2(l, f) * 57.2958f + 22.5f) / 45.0f)) & 7;
            static constexpr int kDiag[8] = { 0, 13, 0, 16, 0, 14, 0, 15 };
            raw = kDiag[sector];
        }
    }
    const ULONGLONG now = GetTickCount64();
    if (!walking) {
        shown = pending = 0;
    } else {
        if (raw != pending) {
            pending = raw;
            pendingSince = now;
        }
        if (pending != shown && now - pendingSince >= 120 && (shown == 0 || now - shownSince >= 200)) {
            shown = pending;
            shownSince = now;
        }
    }
    const uint32_t motion = shown ? Re4rCrouchMotionP2(static_cast<uint16_t>(shown)) : 0;
    if (!motion || !EnsureLayerSetupHook()) {
        if (w.diag) RestoreLegLayerP2(p);
        return;
    }
    const uintptr_t legs = LayerRecord(p, kLegLayer);
    uint16_t current = 0, mode = 0, baseMode = 0;
    mem::Read(legs + 4, current);
    if (!w.moving) {
        mem::Read(legs + 0xA, mode);
        w.savedMotion = current;
        w.savedMode = mode;
        w.moving = true;
        w.legMotion = 0;
    }
    w.diag = true;
    w.walkLegs = true;
    w.walkHips = true;  // its hips with its legs (the diagonal's whole lower body)
    mem::Read(LayerRecord(p, 0) + 0xA, baseMode);
    const uint32_t mirror = baseMode & 0x100;
    if (w.legMotion != motion || w.legMirror != mirror) {
        w.legMotion = motion;
        w.legMirror = mirror;
        SetMotion(p, kLegLayer, motion, 8.0f, 0x40 | mirror);
    }
    MaskLegLayerP2(p);
    mem::Write(legs + 0x24, 1.0f);
    StopWalkVelocityP2();
}
}  // namespace

bool WalkP2Moving() { return g_w2.moving; }

// Its leg layer's joints outside its legs emptied (its hips kept when walkHips), and its root motion (as MaskLegLayer).
void MaskLegLayerP2(uintptr_t p) {
    const WalkP2& w = g_w2;
    const uintptr_t record = LayerRecord(p, kLegLayer);
    uint16_t motion = 0, flags = 0;
    uintptr_t slots = 0;
    if (!w.legMotion || !mem::Read(record + 4, motion) || motion != (w.legMotion & 0xFFFF) || !mem::Read(record + 8, flags) || (flags & 2) ||
        !mem::Read(record + 0xD8, slots) || !slots || !LegJointsOf(p, g_w2.legs))
        return;
    for (size_t i = 0; i < g_w2.legs.leg.size(); ++i) {
        if (w.walkHips ? g_w2.legs.ground[i] : g_w2.legs.leg[i]) continue;
        const uintptr_t slot = slots + i * 0x60;
        for (uintptr_t off : { 0x00u, 0x10u, 0x20u }) {
            mem::Write<uint32_t>(slot + off, 0);
            mem::Write(slot + off + 0xC, 0.0f);
        }
    }
    for (uintptr_t off : { 0xA0u, 0xB0u }) {
        if (off == 0xA0u && g_nativeWalk.load(std::memory_order_relaxed)) continue;
        mem::Write<uint32_t>(record + off, 0);
        mem::Write(record + off + 0xC, 0.0f);
    }
}

// The SetMotion hook (game thread): the game's own request on its leg layer while its walk holds it - kept to be given back, its legs
// set again a frame on (as LowReadyLayerMotion's walk).
uint32_t WalkP2LayerMotion(uint32_t motion, uint32_t& start, uint32_t& speed, uint32_t& mode) {
    WalkP2& w = g_w2;
    const uintptr_t p = actors::Player(1);
    if (!p || !w.moving || !w.walkLegs || !w.legMotion || (motion & 0xFFFF) == (w.legMotion & 0xFFFF)) return motion;
    w.savedMotion = motion;
    w.savedMode = static_cast<uint16_t>(mode);
    uint16_t current = 0;
    float frame = 0.0f;
    if (mem::Read(LayerRecord(p, kLegLayer) + 4, current) && current == (w.legMotion & 0xFFFF) && mem::Read(LayerRecord(p, kLegLayer) + 0x18, frame)) {
        frame += 1.0f;
        std::memcpy(&start, &frame, sizeof(start));
    }
    mode = 0x40 | w.legMirror;
    const float one = 1.0f;
    std::memcpy(&speed, &one, sizeof(speed));
    return w.legMotion;
}

// The game's walk / run right after its legs were given back: from their step (as WalkPhaseStart).
void WalkPhaseStartP2(uint32_t layer, uint32_t motion, uint32_t& start) {
    WalkP2& w = g_w2;
    const uintptr_t p = actors::Player(1);
    uint32_t action = 0;
    if (!p || !w.end.motion || !mem::Read(p + 0x10E0, action) || !LocomotionAction(action)) return;
    const ULONGLONG since = GetTickCount64() - w.end.tick;
    if (since > 300) {
        w.end.motion = 0;
        return;
    }
    // The same kind (walk 0x01-0x03, run 0x04-0x06), or the very same walk (back 0x07, sides 0x0C / 0x0D: its native strafe walks).
    const auto kind = [](uint32_t m) {
        const uint32_t s = m & 0xFF;
        return s >= 1 && s <= 3 ? 1 : s >= 4 && s <= 6 ? 2 : s == 0x07 || s == 0x0C || s == 0x0D ? static_cast<int>(s) : 0;
    };
    if ((motion & 0xFFFF) == 0xFFFF || !kind(motion) || kind(motion) != kind(w.end.motion)) return;
    const float frame = w.end.frame + static_cast<float>(since) * 0.06f;
    std::memcpy(&start, &frame, sizeof(start));
    if (layer == 0) LOG("aim walk, player 2: the game's walk %X from the legs' step %.1f", motion, frame);
}

// AfterMaskBuild's player 2 branch (its update, game thread): its walk's step by the game's frame time.
void AimWalkGameStepP2() {
    uintptr_t clock = 0;
    float dt = 0.0f;
    if (!mem::Read(reinterpret_cast<uintptr_t>(mem::Rva(0xDB209C)), clock) || !clock || !mem::Read(clock + 0x24, dt) || !(dt > 0.0f)) return;
    dt = std::min(dt, 0.1f);
    g_w2GameStepTick = GetTickCount64();
    const ULONGLONG t = g_w2VelocityTick.load(std::memory_order_relaxed);
    const uintptr_t p = g_w2Player.load(std::memory_order_relaxed);
    if (!t || GetTickCount64() - t > 150 || !p || p != actors::Player(1)) return;
    const float vx = g_w2Vx.load(std::memory_order_relaxed), vz = g_w2Vz.load(std::memory_order_relaxed);
    if (vx == 0.0f && vz == 0.0f) return;
    float pos[3]{};
    if (!mem::SafeRead(reinterpret_cast<void*>(p + 0x30), pos, sizeof(pos))) return;
    pos[0] += vx * dt;
    pos[2] += vz * dt;
    mem::SafeWrite(reinterpret_cast<void*>(p + 0x30), pos, sizeof(pos));
}

void RegisterMovement() {
    {
        Feature& mouse = Add({ .id = "player.aim_sensitivity_mouse", .name = "Sensibilité de la visée (souris)",
                               .help = "Multiplie la vitesse de la souris pendant la visée (arme ou couteau). Hors visée, "
                                       "la souris garde la vitesse du jeu.",
                               .category = "Joueur", .kind = Kind::Toggle,
                               .set = [](bool on) {
                                   g_mouseSensOn = on;
                                   if (!on) RestoreParam(g_mouseSens);
                                   return true;
                               },
                               .available = [] { return game::IsSupported(); },
                               .value = 1.5f, .valueMin = 0.1f, .valueMax = 5.0f, .valueFormat = "x%.2f" });
        Feature* const pm = &mouse;
        mouse.tick = [pm] {
            g_mouseSensFactor.store(pm->value, std::memory_order_relaxed);
            TickAimSensitivity();
        };
        Feature& pad = Add({ .id = "player.aim_sensitivity_pad", .name = "Sensibilité de la visée (manette)",
                             .help = "Multiplie la vitesse de la visée au stick droit (horizontale et verticale), au-delà "
                                     "du maximum du jeu (environ 74 degrés par seconde).",
                             .category = "Joueur", .kind = Kind::Toggle,
                             .set = [](bool on) {
                                 g_padSensOn = on;
                                 if (!on) {
                                     RestoreParam(g_padAimYaw);
                                     RestoreParam(g_padAimPitch);
                                 }
                                 return true;
                             },
                             .available = [] { return game::IsSupported(); },
                             .value = 1.5f, .valueMin = 0.1f, .valueMax = 4.0f, .valueFormat = "x%.2f" });
        Feature* const pp = &pad;
        pad.tick = [pp] {
            g_padSensFactor.store(pp->value, std::memory_order_relaxed);
            if (!g_mouseSensOn.load(std::memory_order_relaxed)) TickAimSensitivity();
        };
    }
    Add({ .id = "player.turn_like_aim", .name = "Rotation comme en visée",
          .help = "Hors visée, la souris tourne Chris aussitôt, comme en visée : il ne pivote plus sur place en retard sur la caméra, et en marchant il tourne avec la souris au lieu d'être dirigé lentement. À l'arrêt, ses pas de pivot suivent la rotation. Clavier et souris (à la manette, la caméra suit déjà Chris). Toujours actif à la première personne. Sans effet avec « Caméra libre à l'arrêt » ou « Déplacement selon la direction (RE6) ».",
          .category = "Caméra", .kind = Kind::Toggle,
          .set = [](bool on) {
              g_turnLikeAim = on;
              return true;
          },
          .available = [] { return game::IsSupported(); } });
    Add({ .id = "camera.free_idle", .name = "Caméra libre à l'arrêt",
          .help = "Quand Chris ne bouge pas, la souris (ou le stick droit) fait tourner la caméra autour de lui sans le "
                  "faire pivoter. Dès qu'il se déplace, il pivote pour rattraper la caméra. En visant, il vise où "
                  "regarde la caméra, puis la visée reste celle du jeu.",
          .category = "Caméra", .kind = Kind::Toggle,
          .set = [](bool on) {
              g_freeIdleOn = on;
              if (!on) {
                  SetFreeCamPatches(false);
                  SetKeepCameraYaw(false);
                  SetPadMouseCode(false);
                  hooks::HidePadRightX(false);
                  g_freeCamWasFree = g_aligning = false;
              }
              return true;
          },
          .tick = [] {
              static bool aside = false;  // first person: released once
              if (FirstPersonOn()) {
                  if (!aside) {
                      SetFreeCamPatches(false);
                      SetKeepCameraYaw(false);
                      SetPadMouseCode(false);
                      hooks::HidePadRightX(false);
                      g_freeCamWasFree = g_aligning = false;
                      aside = true;
                  }
                  return;
              }
              aside = false;
              TickFreeCamera();
          },
          .available = [] { return game::IsSupported(); } });
    Feature& loco = Add({ .id = "player.re6_locomotion", .name = "Déplacement selon la direction (RE6)",
                          .help = "Comme dans RE6 : Chris va dans la direction choisie par rapport à la caméra (gauche = "
                                  "vers la gauche de l'écran, arrière = vers la caméra) en se tournant vers elle, et la "
                                  "caméra reste où la souris ou le stick droit la met, qu'il bouge ou non. Clavier et "
                                  "manette. En visant, il vise où regarde la caméra, puis la visée reste celle du jeu. Le "
                                  "curseur règle la vitesse à laquelle il se tourne (degrés par seconde). Pas de "
                                  "demi-tour rapide tant qu'elle est cochée (il n'existe pas dans RE6) : arrière + "
                                  "course, ou la touche de demi-tour du clavier, fait pivoter la caméra vers où va "
                                  "Chris, derrière lui à l'arrêt.",
                          .category = "Joueur", .kind = Kind::Toggle,
                          .available = [] { return game::IsSupported(); },
                          .value = 720, .valueMin = 180, .valueMax = 1800, .valueFormat = "%.0f deg/s" });
    Feature* const pl = &loco;
    loco.set = [pl](bool on) {
        if (on && (!EnsurePadQueryHooks() || !EnsurePlayerRequestHook())) return false;
        g_locoTurnSpeed = pl->value;
        g_cameraDx = 0;  // counts left while it was off
        g_locoOn = on;
        if (!on) {
            ReleaseLocomotion();
            ReleaseLocomotionP2();
        }
        g_freeCamWasFree = g_aligning = false;
        return true;
    };
    loco.tick = [pl] {
        g_locoTurnSpeed.store(pl->value, std::memory_order_relaxed);
        TickRe6LocomotionP2();  // player 2 played by a person on this computer
        static bool aside = false;  // first person: released once
        if (FirstPersonOn()) {
            if (!aside) ReleaseLocomotion();
            aside = true;
            return;
        }
        aside = false;
        TickRe6Locomotion();
    };
    OnRestore(ReleaseLocomotion);
    OnRestore(ReleaseLocomotionP2);
    // The mask builder's call into the DLL always goes back at the unload, whichever option still wants it (2026-11-08:
    // ReleaseMaskHook keeps it while the pad's mouse way is wanted; the game then called the freed stub and crashed).
    RepairStaleMaskCall();  // an earlier instance's left there: the game's call back at once
    OnRestore([] {
        // The leg layer's overlays given back (a hot reload left a quick shot's motion there, frozen, 2026-11-10).
        if (g_shotLayer || g_upperOverlay) {
            g_shotLayer = false;
            g_upperOverlay = false;
            RestoreLegLayer(actors::InGame() ? actors::Player(0) : 0);
        }
        g_groundLegs = false;
        g_padMouseWay = false;
        g_padMouseWayNow = false;
        g_mouseLaserWay = false;
        g_mouseLaserNow = false;
        if (g_maskCall) g_maskCall->Restore();
    });
    OnFrame(TickFirstPersonTurn);  // the first person turns as fast as the aim (keyboard / mouse)
    OnRestore([] {
        ReleaseFirstPersonTurn();
        if (g_afterMouseCall) g_afterMouseCall->Restore();
    });
    OnFrame(TickBoatCamera);  // the airboat's driver turns the camera (free camera / RE6 locomotion)
    OnFrame(FollowPlayerPatches);  // the per-player sites follow their players' objects (made again by a level, a co-op join)
    OnFrame(FollowKeyboardOwner);  // local co-op: the keyboard's reads without a pad index are player 2's when it plays on it
    OnFrame(TickWalkDiagonalsP2);  // local co-op: player 2's walk diagonals out of the actions
    OnRestore([] {
        SetKeyboardPlayer2(false);
        hotkeys::SetOtherPlayerDevices(false, false);
    });
    SetShortcutDeviceOwner(&ShortcutDeviceOwner);  // local co-op: the shortcuts of player 2's device are player 2's
    OnRestore([] { SetShortcutDeviceOwner(nullptr); });
    struct NativeSpeed {
        const char* id;
        const char* name;
        const char* help;
    };
    static constexpr NativeSpeed kNativeSpeeds[] = {
        { "player.re6_locomotion_game_walk", "Déplacement RE6 : marche du jeu (pas de côté)",
          "Grisée sans « Déplacement selon la direction (RE6) ». En marchant (sans la touche de course), Chris se déplace "
          "comme dans le jeu de base : pas de côté, recul, caméra derrière lui (comme RE4 et RE5)." },
        { "player.re6_locomotion_game_run", "Déplacement RE6 : course du jeu (tank)",
          "Grisée sans « Déplacement selon la direction (RE6) ». En courant (touche de course ou course verrouillée, "
          "sans le sprint), Chris court comme dans le jeu de base : en tank, la souris ou le stick le dirige, caméra "
          "derrière lui." },
        { "player.re6_locomotion_game_sprint", "Déplacement RE6 : sprint du jeu (tank)",
          "Grisée sans « Déplacement selon la direction (RE6) ». En sprintant (« Sprint (tenir la course) »), Chris "
          "sprinte en tank comme dans RE6 : la souris ou le stick le dirige, caméra derrière lui." },
    };
    for (int k = 0; k < 3; ++k)
        Add({ .id = kNativeSpeeds[k].id, .name = kNativeSpeeds[k].name, .help = kNativeSpeeds[k].help,
              .category = "Joueur", .kind = Kind::Toggle,
              .set = [k](bool on) {
                  g_locoNative[k] = on;
                  return true;
              },
              .available = [] { return game::IsSupported() && g_locoOn.load(std::memory_order_relaxed); } });
    Feature& walk = Add({ .id = "player.aim_walk", .name = "Marcher pendant les actions (prototype)",
                          .help = "Les directions font marcher Chris (en pas de côté, il reste tourné du même côté) "
                                  "pendant la visée (début et fin compris), le tir, les lancers, le rechargement, le "
                                  "changement d'arme, les soins, la visée et les coups de couteau. Jambes en marche, haut "
                                  "du corps dans l'action. Les collisions du jeu s'appliquent. Le curseur règle la "
                                  "vitesse.",
                          .category = "Joueur", .kind = Kind::Toggle,
                          .available = [] { return game::IsSupported(); },
                          .value = 120, .valueMin = 30, .valueMax = 400, .valueFormat = "%.0f" });
    Feature* const pw = &walk;
    walk.set = [](bool on) {
        g_walkOn = on;
        if (on) return EnsureLayerSetupHook() && EnsureMaskHook();
        ReleaseMaskHook();
        RestoreLegLayer(actors::Player(0));
        RestoreLegLayerP2(actors::Player(1));
        if (g_setupCall) g_setupCall->Restore();
        return true;
    };
    walk.tick = [pw] {
        g_speed.store(pw->value, std::memory_order_relaxed);
        TickAimWalk();
        TickAimWalkP2();  // a person playing player 2 here (local co-op)
    };
    Feature& run = Add({ .id = "player.action_run", .name = "Courir pendant les actions",
                         .help = "Avec « Marcher pendant les actions » : la touche de course fait courir Chris (en "
                                 "avançant) pendant le rechargement, le changement d'arme et les soins. En visant, il "
                                 "marche toujours. Le curseur règle la vitesse de course (426 = celle du jeu).",
                         .category = "Joueur", .kind = Kind::Toggle,
                         .available = [] { return game::IsSupported(); },
                         .value = 426, .valueMin = 200, .valueMax = 700, .valueFormat = "%.0f" });
    Feature* const pr = &run;
    run.set = [](bool on) {
        g_actionRun = on;
        return true;
    };
    run.tick = [pr] { g_runSpeed.store(pr->value, std::memory_order_relaxed); };
    Add({ .id = "player.aim_run", .name = "Courir aussi en visant",
          .help = "Avec « Marcher pendant les actions » : la touche de course fait aussi courir Chris (en avançant) "
                  "pendant la visée, son démarrage, le tir et le couteau. Vitesse : le curseur de « Courir pendant les "
                  "actions ». Active « Pas de rechargement avec la course », sinon viser + courir recharge.",
          .category = "Joueur", .kind = Kind::Toggle,
          .set = [](bool on) {
              g_aimRun = on;
              return true;
          },
          .available = [] { return game::IsSupported(); } });
    Add({ .id = "player.toggle_run", .name = "Course en bascule",
          .help = "Un appui bref sur la touche de course lance la course, un autre l'arrête (plus besoin de la tenir). "
                  "Avec « Sprint », tenir la touche fait sprinter.",
          .category = "Joueur", .kind = Kind::Toggle,
          .set = [](bool on) {
              if (on && (!EnsurePadQueryHooks() || !EnsureMaskHook())) return false;
              g_toggleRun = on;
              if (!on) ReleaseMaskHook();
              if (!on) StopToggleRun();
              return true;
          },
          .tick = TickToggleRun,
          .available = [] { return game::IsSupported(); } });
    Feature& sprint = Add({ .id = "player.sprint", .name = "Sprint (tenir la course)",
                            .help = "Avec « Course en bascule » : tenir la touche de course plus d'un quart de seconde fait "
                                    "sprinter Chris (course et animation accélérées ; pas pendant les actions ni en mourant) ; la relâcher "
                                    "revient à la course. Le curseur règle l'accélération.",
                            .category = "Joueur", .kind = Kind::Toggle,
                            .available = [] { return game::IsSupported(); },
                            .value = 3.0f, .valueMin = 1.1f, .valueMax = 4.0f });  // x3 by default (user)
    Feature* const ps = &sprint;
    sprint.set = [](bool on) {
        g_sprintOn = on;
        if (!on) {
            g_sprinting = false;
            SetSprintScale(0, false);
        }
        return true;
    };
    sprint.tick = [ps] { g_sprintFactor.store(ps->value, std::memory_order_relaxed); };
    Add({ .id = "player.low_ready_re6", .name = "Pose basse au pistolet (RE6)",
          .help = "Hors visée, un pistolet en main : le haut du corps prend la pose basse de RE6 (arme tenue vers le bas, "
                  "comme Leon), les jambes restent celles du jeu (à l'arrêt, en marchant, en courant ; pas en sprint). "
                  "Le fichier vient de tools/import_re6_motions.py.",
          .category = "Joueur", .kind = Kind::Toggle,
          .set = [](bool on) {
              if (on && !EnsureLayerSetupHook()) return false;
              if (on && !EnsureSetMotionHook()) LOG("low ready: no SetMotion hook, the game's own leg layer will flash");
              g_lowReadyOn = on;
              if (!on && g_upperOverlay) RestoreLegLayer(actors::Player(0));
              return true;
          },
          .available = [] { return game::IsSupported(); } });
    OnFrame(TickLowReadyAlone);
    Add({ .id = "player.re9_close_aim", .name = "Changer de posture selon la distance (RE9)",
          .help = "Comme dans Resident Evil Requiem : en visant, un ennemi tout près devant Chris (moins de 1,70 m) ou un mur juste "
                  "devant lui (moins de 1,10 m) lui fait ramener son arme contre lui pour tirer de près (la visée de près de Leon), puis il "
                  "revient à sa visée normale quand plus rien n'est près ; s'il arrête de viser tout près, il joue la fin de cette visée. "
                  "Pour chaque type d'arme (pistolets et magnums, pistolets mitrailleurs, fusils d'assaut, fusils à pompe longs et "
                  "courts). Les jambes restent celles du jeu (et de la marche pendant les actions). Les leans au coin d'un mur sont "
                  "toujours actifs : Chris se décale pour viser au-delà du coin, la caméra passe de son côté, et avec une arme à deux "
                  "mains il la prend dans la main de ce côté.",
          .category = "Joueur", .kind = Kind::Toggle,
          .set = [](bool on) {
              if (on && (!EnsureSetMotionHook() || !EnsurePadQueryHooks())) return false;
              g_closeAimOn = on;
              return true;
          },
          .available = [] { return game::IsSupported(); } });
    Add({ .id = "player.re9_draw_after_struggle", .name = "Changer de visée après une lutte (RE9)",
          .help = "Comme dans Resident Evil Requiem : après s'être libéré d'un ennemi qui le tenait, une visée dans les 5 secondes "
                  "commence par le dégainer de Leon et se fait à une main (près d'un mur ou d'un ennemi, sa variante de près, et le "
                  "passage de l'une à l'autre) ; elle redevient normale 4 secondes après le dégainer ou le dernier tir. Pour chaque type "
                  "d'arme.",
          .category = "Joueur", .kind = Kind::Toggle,
          .set = [](bool on) {
              if (on && (!EnsureSetMotionHook() || !EnsurePadQueryHooks() || !EnsurePlayerShotHooks())) return false;
              g_drawAfterStruggleOn = on;
              return true;
          },
          .available = [] { return game::IsSupported(); } });
    // The leans and the axe's guard are always on (user, 2026-11-28: "the leans by default, without an option"; "the axe's guard and strike
    // in place of the aim"): their checks run on the game thread (HookQuery), the layers every frame here.
    OnFrame([] {
        static bool hooked = false;
        if (!hooked && actors::InGame() && game::IsSupported()) hooked = EnsureSetMotionHook() && EnsurePadQueryHooks();
        if (hooked) TickCloseAim();
    });
    OnRestore([] {
        const uintptr_t p = actors::InGame() ? actors::Player(0) : 0;
        ReleasePosture(p, "unload");
        if (const uint32_t fill = g_postureLegFill.exchange(0); fill && p) {  // (still fading out)
            uint16_t legs = 0;
            if (mem::Read(LayerRecord(p, 3) + 4, legs) && legs == (fill & 0xFFFF)) mem::Write(LayerRecord(p, 3) + 0x14, 0.0f);
        }
        g_fillFadeStart = 0;
    });
}

// quick_knife.cpp's "Quick shot (RE9)" (it unticks RE6's, sharing its timing - user) and player.cpp's Fire hook.
void SetRe9QuickShot(bool on) { g_re9QuickShotOn = on; }
// camera.cpp's iron sight: none in RE9's gun postures (user, 2026-11-28: "remove the iron sight for every posture change: the quick shot, but
// also the close aim and the leans" - their motions hold the gun elsewhere than RE5's aim, the eye went through it).
bool Re9QuickPostureOn() { return g_postureActive.load(std::memory_order_relaxed) == 1; }
// player.cpp's women's aim grip: a posture on player 1 (0 none, 1 a gun's, 2 the axe's).
int Re9PostureKind() { return g_postureActive.load(std::memory_order_relaxed); }
void NotePlayer1Shot() {
    const DWORD now = GetTickCount();
    g_lastPlayerShot = now ? now : 1;
}
void StartRe9QuickPosture() {
    const DWORD now = GetTickCount();
    g_quickAsked = now ? now : 1;
}
// A family of RE9's postures in hand (its quick shot: quick_knife.cpp).
bool Re9PostureGun(uint16_t item) {
    const int family = AimFamily(item);
    return family >= 0 && family <= 4;
}

// swaps.cpp's SetMotion hook (game thread): while a posture holds player 1's layers 0-2 (the axe's guard 3-5 too), the game's own request
// there in the posture's actions is kept as the motion to give back and ours goes on at its frame (as the low ready); an emptied layer stays
// empty; the game's other actions (reload, weapon change, a pump's shot, the put-away) get their own.
uint32_t Re9PostureLayerMotion(uintptr_t unit, uint32_t layer, uint32_t motion, uint32_t& start, uint32_t& speed, uint32_t& mode) {
    const int active = g_postureActive.load(std::memory_order_relaxed);
    if (!active || layer > 5 || !unit || g_ownSetMotion > 0 || unit != actors::Player(0) || EmptyMotion(motion)) return motion;
    const uint32_t ours = layer < 3 ? g_postureUpper[layer].load(std::memory_order_relaxed) : g_postureLegs.load(std::memory_order_relaxed);
    uint32_t action = 0;
    if (!ours || (motion & 0xFFFF) == (ours & 0xFFFF) || !mem::Read(unit + 0x10E0, action) || !PostureAction(active, unit, layer, action))
        return motion;
    g_gameLayer[layer] = motion;
    g_gameMode[layer] = mode;
    uint16_t current = 0;
    float frame = 0.0f, length = 0.0f;
    const uintptr_t record = LayerRecord(unit, layer);
    if (!(mem::Read(record + 4, current) && current == (ours & 0xFFFF) && mem::Read(record + 0x18, frame))) frame = 0.0f;
    // The axe's pierce at its end: the game's request is its next blow, the attack held (user, 2026-11-28: "holding the attack Chris froze at
    // the end until I let go; as with the knife, the blow should play again") - from its start.
    if (g_postureStrike.load(std::memory_order_relaxed) && AxeStrikeAction(action) && mem::Read(record + 0x1C, length) && length > 2.0f &&
        frame >= length - 2.0f)
        frame = 0.0f;
    std::memcpy(&start, &frame, sizeof(start));
    const float one = 1.0f;  // a held pose's request carries speed 0: ours plays
    std::memcpy(&speed, &one, sizeof(speed));
    return ours;
}

// quick_knife.cpp's HookQuery (game thread), at most every 100 ms: player 1 held by an enemy (its end = a struggle won: the draw); while he
// aims a firearm of a family: an enemy alive within 170 cm ahead (60 degrees either side of his facing, 1.5 m up or down; 200 cm to stop:
// user, 2026-11-28, at 110 "it starts too late, I am already too close"), the game's ledge probe meeting a wall at his chest's height along
// his facing - within 110 cm (130 to stop) for the close aim, within 70 cm (85) for a lean - and then room on its right / left (the same
// probe 55 cm to that side meeting nothing within 110 cm: a corner to lean out of).
void CloseAimGameTick() {
    const DWORD now = GetTickCount();
    if (now - g_closeNearSeen.load(std::memory_order_relaxed) < 100) return;
    g_closeNearSeen = now ? now : 1;
    const uintptr_t p = actors::InGame() ? actors::Player(0) : 0;
    if (g_drawAfterStruggleOn.load(std::memory_order_relaxed) && p) {
        // Only the game's grabs: not the trainer's own moves played against an enemy (user, 2026-11-29: "the draw comes even after a melee
        // move, it must only follow a release" - its carrier action 0x81 near an enemy in a holding action counted as held). A knife escape's
        // move begins the release.
        const bool held = PlayerHeldByEnemy(p) && !PlayerInWeskerMove(p);
        if (!held && g_heldByEnemy.load(std::memory_order_relaxed)) {
            g_struggleEnded = now ? now : 1;
            LOG("RE9 posture: let go by an enemy's grab - the next aim draws");
        }
        g_heldByEnemy = held;
    }
    bool enemy = false, wall = false, wallClose = false, right = false, left = false;
    float me[3]{}, wallAt = 0.0f;
    if (CloseAimAiming(p) && mem::SafeRead(reinterpret_cast<void*>(p + 0x30), me, sizeof(me))) {
        const float yaw = QuatYaw(p), fx = std::sin(yaw), fz = std::cos(yaw);
        // From where he stood before a lean's step (its left: the skeleton's +x, (cos, -sin) of his facing).
        const float offset = g_leanOffset.load(std::memory_order_relaxed);
        me[0] -= offset * std::cos(yaw);
        me[2] += offset * std::sin(yaw);
        const float enemyReach = g_closeNear.load(std::memory_order_relaxed) ? 200.0f : 170.0f;
        for (uintptr_t e : actors::Enemies()) {
            float at[3]{};
            int16_t health = 0;
            if (!mem::SafeRead(reinterpret_cast<void*>(e + 0x30), at, sizeof(at)) || (mem::Read(e + 0x1364, health) && health <= 0)) continue;
            const float dx = at[0] - me[0], dz = at[2] - me[2], d = std::hypot(dx, dz);
            if (d > enemyReach || std::fabs(at[1] - me[1]) > 150.0f) continue;
            if (d < 1.0f || (dx * fx + dz * fz) / d > 0.5f) {
                enemy = true;
                break;
            }
        }
        EnvHit hit;
        if (EnvProbe(me, yaw, 120.0f, 130.0f, 10.0f, hit)) {
            wallAt = std::hypot(hit.point[0] - me[0], hit.point[2] - me[2]);
            wallClose = wallAt < (g_wallClose.load(std::memory_order_relaxed) ? 130.0f : 110.0f);
            wall = wallAt < (g_wallAhead.load(std::memory_order_relaxed) ? 85.0f : 70.0f);
        }
        if (wall) {
            // His right in the world: the facing (sin, cos) turned a quarter to -x (the skeletons' right is -x).
            const float rx = -std::cos(yaw), rz = std::sin(yaw);
            const float atRight[3] = { me[0] + rx * 55.0f, me[1], me[2] + rz * 55.0f }, atLeft[3] = { me[0] - rx * 55.0f, me[1], me[2] - rz * 55.0f };
            EnvHit side;
            right = !EnvProbe(atRight, yaw, 120.0f, 110.0f, 10.0f, side);
            left = !EnvProbe(atLeft, yaw, 120.0f, 110.0f, 10.0f, side);
        }
    }
    if (enemy != g_closeNear.load(std::memory_order_relaxed) || wall != g_wallAhead.load(std::memory_order_relaxed) ||
        wallClose != g_wallClose.load(std::memory_order_relaxed))
        LOG("RE9 posture: enemy near %d, wall in front %d (%.0f cm), to lean %d (room right %d, left %d)", enemy, wallClose, wallAt, wall, right,
            left);
    g_closeNear = enemy;
    g_wallAhead = wall;
    g_wallClose = wallClose;
    g_roomRight = right;
    g_roomLeft = left;
}
}  // namespace features
