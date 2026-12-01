// "Endurance" (user, 2026-10-26, after a mod's HUD: a second ring outside the health ring): each free melee move or dodge
// of the trainer costs 500 stamina points (1000 at first; a slider raises the points and the arc with them). At 0 a
// red arc fills over it and, until it is full, none of the trainer's melee moves, dodges, quick shots or parries can
// be used; then the red arc goes and the stamina refills slowly. Two sliders: the red arc's time, the refill speed.
// Gates: swaps.cpp (PlayFreeMove, PlayDodge, PlayAimDodge, PlayFixedDodge), wesker_moves.cpp (StartCombatMove, not its
// chained catch nor a parry's forced riposte), parry.cpp (the RE4 / RE6 presses; the RE6, guard and throw parries cost
// 500 too, not the knife parry), quick_knife.cpp (the quick shot).
// The ring is drawn around player 1's health ring (its place measured on the user's screen); its colour is in Affichage.
// Free but holding the refill (stamina and red arc) while they play, as the sprint (user, 2026-10-26): the game's melee
// moves and dodges, Wesker's guard (the RE7 parry), the ground rolls, the grab struggles. The RE7 parry stays possible
// with the red arc; "Endurance stricte" refuses it and the game's melee prompts then, and makes them cost 500 (the
// game's dodges never: user). Dying empties it, and with 1 health (dying, or after it) the red arc waits for a heal; any
// heal fills it at once. While the red arc fills Chris takes his injured pose (the game's own: its story injury test).
#include "common/actors.hpp"
#include "common/features.hpp"
#include "common/game.hpp"
#include "common/log.hpp"
#include "common/mem.hpp"

#include <windows.h>

#include <MinHook.h>

#include <imgui.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>

namespace features {
std::string Player1NativeMoveId(uintptr_t p, uint32_t action);  // swaps.cpp: the free melee move player 1's action plays
float MoveCostOf(const std::string& featureId);              // melee_tuning.cpp: its "Coût" (-1: the default)
void TickNativeCost();                                       // below
bool PauseMenuIsShown();      // pickup.cpp
bool Player1Sprinting();      // movement.cpp: the trainer's sprint running
uintptr_t Player1Cockpit();   // player.cpp: player 1's HUD
bool Player1HudShown();       // player.cpp: the health ring on screen
bool EnsureCockpitWatch();    // player.cpp
bool EnsurePauseMenuWatch();  // pickup.cpp
bool EnsurePromptPressHook(); // action_log.cpp: the prompt presses
bool EnsureSetMotionHook();   // swaps.cpp: the stamina-out pose kept through the game's leg-layer requests (movement.cpp)
bool Player1InMeleeAttack();  // wesker_moves.cpp: the game's melee moves, the trainer's strikes, the escapes
bool Player1InTrainerDodge(); // wesker_moves.cpp: a trainer dodge or getup, RE6's slide / dives under the aim
bool WeskerGuardPlaying();    // wesker_moves.cpp: the RE7 parry's guard
bool Player1Dying();          // dying.cpp
bool Player1RingOnLeft();     // player.cpp: his character left-handed by the game
bool SplitHudPoint(int player, float x, float y, ImVec2& out, float& scale);  // knife_icon.cpp: the local co-op split screen's HUD
bool PlayerHudShown(int index);  // player.cpp: a player's own HUD on screen
bool Player2Local();             // player.cpp: a person plays player 2 on this computer
bool Player2Sprinting();         // movement.cpp: player 2's own sprint (its run toggle's)
bool PlayerCharacterLeftHanded(int index);  // player.cpp: its HUD mirrored
bool TimeDilationSlowing();   // time_speed.cpp: "Vitesse du temps" slowing the game
float WorldTimeSpeed();       // time_speed.cpp: the world's time speed (sFps +0x2C: the game's x the trainer's slow motions)
float Player1TimeSpeed();     // time_speed.cpp: the time speed player 1 lives at
void StopTimeDilation();      // time_speed.cpp

namespace {
// The costs (user, 2026-10-26: one slider each): the trainer's actions (500), the game's prompts under "Endurance
// stricte" (200), RE6's techniques once imported (500, unused yet), the RE6 parry's counter (500), Wesker's guard (the
// RE7 parry, under "Endurance stricte" only: 200).
std::atomic<float> g_costTrainer{ 500.0f }, g_costNative{ 200.0f }, g_costRe6{ 500.0f }, g_costRe6Counter{ 500.0f },
    g_costRe7Guard{ 200.0f };
constexpr float kBasePoints = 1000.0f;   // the arc of the mod's picture
constexpr float kBaseSpan = 3.14159265f; // 1000 points = half a turn

std::atomic<bool> g_on{ false };
std::atomic<float> g_max{ 1000.0f }, g_regen{ 150.0f }, g_exhaustSeconds{ 3.0f };
// Around the health ring (measured on the user's screenshots at 2048x1280, 2026-10-26; the sliders that placed it are
// gone: user): its centre and radius as parts of the screen.
constexpr float kCentreX = 0.8135f, kCentreY = 0.8275f, kRadius = 0.098f;
// The left ring of a left-handed player 1 (Sheva, user's screenshots 2026-10-26): circles fitted on the pixels of the
// arc (known place and size: the scale) and of her ring, its dark pulse included (the bright part alone put it 10 px
// too high: user "too high"): (0.1885, 0.8240) and (0.1882, 0.8272) on two pictures - the right ring's height (the
// same fit on Chris's picture: (0.8140, 0.8268) for the arc's (0.8135, 0.8275)), near the right one's mirror (0.1865).
constexpr float kLeftCentreX = 0.1883f, kLeftCentreY = kCentreY;
std::atomic<float> g_thickness{ 1.0f };
// "Endurance : coût du sprint" (user, 2026-10-26): checked, the trainer's sprint drains the slider's points per second;
// unchecked it costs nothing; the stamina never refills while sprinting. Either way it stops while the red arc fills (movement.cpp).
std::atomic<bool> g_sprintCostOn{ false };
std::atomic<float> g_sprintCost{ 150.0f };
// Its second checkbox "seulement en mode stricte" (user, 2026-11-12: "in strict mode the sprint lowers the stamina, in normal mode it only
// holds the refill"): the cost with "Endurance stricte" only.
std::atomic<bool> g_sprintStrictOnly{ false };
// "Endurance : le ralenti consomme" (user, 2026-10-26): "Vitesse du temps" slowing the game drains the slider's points
// per second (real time) and never refills meanwhile; at 25 % it stops by itself and under 25 % it is refused.
std::atomic<bool> g_slowCostOn{ false };
std::atomic<float> g_slowCost{ 50.0f };
constexpr float kSlowFloor = 0.25f;
// Its own colour (user, 2026-10-26: "to tell it apart from the health ring, or make it the same"), 0xRRGGBB.
std::atomic<uint32_t> g_colour{ 0x15920D };
float g_stamina = 1000.0f;   // render thread
bool g_exhausted = false;
float g_red = 0.0f;          // the red arc, 0..1
LARGE_INTEGER g_last{};
// "Endurance stricte" (user, 2026-10-26): the game's melee prompts and the RE7 parry refused while the red arc fills,
// each costing 500.
std::atomic<bool> g_strict{ false };
// "Endurance : pose d'épuisement de RE6": while the red arc fills, RE6's stamina-out upper body (movement.cpp) instead of the injured pose.
std::atomic<bool> g_re6Pose{ false };
std::atomic<DWORD> g_lastSpend{ 0 };
std::atomic<bool> g_injuredPose{ false };  // read by the game's thread (HookStoryInjured)
// Dying and healing (user, 2026-10-26: "while health is 1 the red arc cannot fill; out of dying there is no stamina
// until a heal; any heal fills it at once"). A heal = health above what it was a second ago (a parry gives back the
// blow's health at once: not a heal), not the revive (the rise that ends dying).
bool g_needHeal = false;
// player.cpp (user, 2026-10-26): "Soigner le joueur" is a heal even while dying, and "Vie max" scaling his health is none (its slider filled the stamina: "healed (12 -> 16)").
std::atomic<bool> g_trainerHeal{ false }, g_healthRescaled{ false };
uintptr_t g_healthOf = 0;
int16_t g_healthRef = 0;
DWORD g_lowSince = 0;
// Dying last frame: the health rise that ends it is the revive (user, 2026-10-26: a 2 s window after it also ate a
// heal taken 0.7 s after the RE6 getup, 3 -> 1000, and left the stamina stuck), any later rise a heal.
bool g_wasDying = false;

void Exhaust(const char* why) {
    if (!g_exhausted) LOG("stamina: %s, the red arc fills", why);
    g_stamina = 0.0f;
    g_exhausted = true;
    g_red = 0.0f;
}

// Player 1's health this frame: dying empties the stamina, a heal fills it. False while the red arc must wait.
bool WatchHealth(uintptr_t p, float max) {
    int16_t health = 0;
    if (!mem::Read(p + 0x1364, health)) return true;
    const DWORD now = GetTickCount();
    if (p != g_healthOf) {
        g_healthOf = p;
        g_healthRef = health;
        g_lowSince = 0;
        g_needHeal = false;
    }
    if (g_healthRescaled.exchange(false)) {
        g_healthRef = health;
        g_lowSince = 0;
    }
    if (g_trainerHeal.exchange(false) && health > 1) {
        LOG("stamina: the trainer's heal, full");
        g_stamina = max;
        g_exhausted = false;
        g_red = 0.0f;
        g_needHeal = false;
        g_wasDying = false;
        g_healthRef = health;
        g_lowSince = 0;
        return true;
    }
    if (Player1Dying()) {
        Exhaust("dying");
        g_needHeal = true;
        g_wasDying = true;
        g_healthRef = health;
        return false;
    }
    if (g_wasDying) {  // the revive: its health is no heal
        g_wasDying = false;
        g_healthRef = health;
        g_lowSince = 0;
        LOG("stamina: out of dying (health %d), a heal fills it", health);
    } else if (health > g_healthRef) {
        LOG("stamina: healed (%d -> %d), full", g_healthRef, health);
        g_stamina = max;
        g_exhausted = false;
        g_red = 0.0f;
        g_needHeal = false;
        g_healthRef = health;
        g_lowSince = 0;
    } else if (health < g_healthRef) {
        if (!g_lowSince) {
            g_lowSince = now | 1;
        } else if (now - g_lowSince >= 1000) {
            g_healthRef = health;
            g_lowSince = 0;
        }
    } else {
        g_lowSince = 0;
    }
    return !g_needHeal && health > 1;
}

// What holds the refill without costing: the sprint (its cost apart), the game's melee moves (not the knife's slashes
// 0x3A / 0x3E) and the trainer's strikes, the dodges (Quick Duck 0x50, rolls 0x51-0x55: the forward ground roll too),
// Wesker's guard, the DLC back roll (getup 0x97 playing motion 0x720), the struggles (held 0x80000000 / 0x82 / 0x84).
bool RefillHeld(uintptr_t p) {
    uint32_t action = 0, motion = 0;
    if (!mem::Read(p + 0x10E0, action)) return false;
    if (Player1Sprinting() || WeskerGuardPlaying() || Player1InTrainerDodge()) return true;
    if (action != 0x3A && action != 0x3E && Player1InMeleeAttack()) return true;
    if ((action >= 0x50 && action <= 0x55) || action == 0x80000000 || action == 0x82 || action == 0x84) return true;
    return action == 0x97 && mem::Read(p + 0x384, motion) && (motion & 0xFFFF) == 0x720;
}

// The game's story injury test (RVA 0x76AF10, thiscall(player) -> bool; its callers then put the injured locomotion
// type +0x1E30 = 6 and pose state +0x1E2D = 1, as low health does): player 1 injured while the red arc fills.
using StoryInjuredFn = bool(__fastcall*)(void* player, void* edx);
StoryInjuredFn g_storyInjured = nullptr;

bool __fastcall HookStoryInjured(void* player, void* edx) {
    if (g_injuredPose.load(std::memory_order_relaxed) && reinterpret_cast<uintptr_t>(player) == actors::Player(0)) return true;
    return g_storyInjured(player, edx);
}

bool EnsureInjuredHook() {
    static bool hooked = false;
    if (hooked) return true;
    const uint8_t expected[] = { 0x80, 0xB9, 0xDC, 0x1B, 0x00, 0x00, 0x00, 0x74, 0x03 };  // cmp byte [ecx+1BDCh], 0; je
    uint8_t* target = mem::Rva(0x76AF10);
    if (!mem::IsGameCode(target, sizeof(expected)) || std::memcmp(target, expected, sizeof(expected)) != 0) {
        LOG("stamina: injured test, unexpected bytes %s", mem::Hex(target, sizeof(expected)).c_str());
        return false;
    }
    mem::EnsureExecutable(target, sizeof(expected));
    MH_STATUS st = MH_CreateHook(target, reinterpret_cast<void*>(&HookStoryInjured), reinterpret_cast<void**>(&g_storyInjured));
    if (st != MH_OK && st != MH_ERROR_ALREADY_CREATED) return false;
    st = MH_EnableHook(target);
    if (st != MH_OK && st != MH_ERROR_ENABLED) return false;
    hooked = true;
    LOG("stamina: injured test hook installed at %p", target);
    return true;
}

void Tick() {
    TickNativeCost();
    LARGE_INTEGER now{}, freq{};
    QueryPerformanceCounter(&now);
    QueryPerformanceFrequency(&freq);
    float dt = g_last.QuadPart ? static_cast<float>(now.QuadPart - g_last.QuadPart) / freq.QuadPart : 0.0f;
    g_last = now;
    if (dt > 0.1f) dt = 0.1f;
    const float max = g_max.load(std::memory_order_relaxed);
    const uintptr_t p = actors::InGame() ? actors::Player(0) : 0;
    if (!g_on.load(std::memory_order_relaxed) || !p) {
        g_stamina = max;
        g_exhausted = false;
        g_red = 0.0f;
        g_needHeal = false;
        g_healthOf = 0;
        g_injuredPose = false;
        return;
    }
    if (PauseMenuIsShown()) return;
    // The refill and the red arc in the game's time (user, 2026-11-15: "slowing the time, or stopping it by opening the inventory, the
    // bar goes on refilling: I can cheat by pausing in the inventory to start again with a full bar; time stopped, no refill; slower,
    // a slower refill"): the world's speed (the inventory's slow motion, "Vitesse du temps", the perfect dodge's, a slowed melee),
    // nothing with the game in the background (it pauses). The sprint's drain in player 1's own time; the slow motion's own cost per
    // real second (its option's rule).
    DWORD pid = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &pid);
    const bool front = pid == GetCurrentProcessId();
    const float gameDt = front ? dt * WorldTimeSpeed() : 0.0f;
    const float playerDt = front ? dt * Player1TimeSpeed() : 0.0f;
    const bool mayFill = WatchHealth(p, max);
    g_injuredPose = g_exhausted && !g_re6Pose.load(std::memory_order_relaxed);
    const bool held = RefillHeld(p);
    if (g_exhausted) {
        // Emptied by a move during the slow motion: it stops too.
        if (g_slowCostOn.load(std::memory_order_relaxed) && TimeDilationSlowing()) StopTimeDilation();
        if (!mayFill || held) return;
        const float seconds = std::max(0.1f, g_exhaustSeconds.load(std::memory_order_relaxed));
        g_red += gameDt / seconds;
        if (g_red >= 1.0f) {
            g_red = 0.0f;
            g_exhausted = false;
            g_stamina = 0.0f;
            LOG("stamina: red arc full, refilling");
        }
        return;
    }
    if (g_slowCostOn.load(std::memory_order_relaxed) && TimeDilationSlowing()) {
        g_stamina -= g_slowCost.load(std::memory_order_relaxed) * dt;
        if (g_stamina <= kSlowFloor * max) {
            g_stamina = std::max(0.0f, std::min(g_stamina, kSlowFloor * max));
            LOG("stamina: 25 %% reached, slow motion stopped");
            StopTimeDilation();
        }
        return;
    }
    // Sprinting it never refills, its cost or not (user, 2026-10-26).
    if (Player1Sprinting()) {
        if (!g_sprintCostOn.load(std::memory_order_relaxed) ||
            (g_sprintStrictOnly.load(std::memory_order_relaxed) && !g_strict.load(std::memory_order_relaxed)))
            return;
        g_stamina -= g_sprintCost.load(std::memory_order_relaxed) * playerDt;
        if (g_stamina <= 0.0f) Exhaust("emptied by the sprint");
        return;
    }
    if (held) return;
    g_stamina = std::min(max, g_stamina + g_regen.load(std::memory_order_relaxed) * gameDt);
}

// Player 2's own stamina (local co-op, a person playing it on this computer; user, 2026-11-20: "Sheva has no stamina bar, neither at the top
// nor at the bottom"): the same bar and rules on its own actions - the refill and the red arc in the game's time, held while it sprints,
// dodges or struggles, its sprint's cost (the same options), empty while dying and full again at a heal; its sprint (movement.cpp) and its
// dodges (swaps.cpp PlayDodgeP2) refused while its red arc fills, its dodges paying their cost with "Endurance stricte".
struct SecondStamina {
    float stamina = 1000.0f, red = 0.0f;
    bool exhausted = false, needHeal = false, wasDying = false;
    uintptr_t of = 0;
    int16_t ref = 0;
    DWORD lowSince = 0, lastSpend = 0;
    LARGE_INTEGER last{};
};
SecondStamina g_p2;
bool P2StaminaActive() { return g_on.load(std::memory_order_relaxed) && actors::InGame() && Player2Local() && actors::Player(1); }

void ExhaustP2(const char* why) {
    if (!g_p2.exhausted) LOG("stamina, player 2: %s, the red arc fills", why);
    g_p2.stamina = 0.0f;
    g_p2.exhausted = true;
    g_p2.red = 0.0f;
}

void TickP2() {
    SecondStamina& s = g_p2;
    LARGE_INTEGER now{}, freq{};
    QueryPerformanceCounter(&now);
    QueryPerformanceFrequency(&freq);
    float dt = s.last.QuadPart ? static_cast<float>(now.QuadPart - s.last.QuadPart) / freq.QuadPart : 0.0f;
    s.last = now;
    if (dt > 0.1f) dt = 0.1f;
    const float max = g_max.load(std::memory_order_relaxed);
    const uintptr_t p = P2StaminaActive() ? actors::Player(1) : 0;
    if (!p) {
        s.stamina = max;
        s.exhausted = s.needHeal = s.wasDying = false;
        s.red = 0.0f;
        s.of = 0;
        return;
    }
    if (PauseMenuIsShown()) return;
    DWORD pid = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &pid);
    const float gameDt = pid == GetCurrentProcessId() ? dt * WorldTimeSpeed() : 0.0f;
    // Its health: dying empties it, a heal (a rise kept a moment, not the revive) fills it.
    int16_t health = 0;
    float dyingLeft = 0.0f;
    bool mayFill = true;
    if (mem::Read(p + 0x1364, health)) {
        const DWORD tick = GetTickCount();
        if (p != s.of) {
            s.of = p;
            s.ref = health;
            s.lowSince = 0;
            s.needHeal = false;
        }
        const bool dying = health == 1 && mem::Read(p + 0x1BAC, dyingLeft) && dyingLeft > 0.0f;
        if (dying) {
            ExhaustP2("dying");
            s.needHeal = s.wasDying = true;
            s.ref = health;
            mayFill = false;
        } else if (s.wasDying) {
            s.wasDying = false;
            s.ref = health;
            s.lowSince = 0;
        } else if (health > s.ref) {
            LOG("stamina, player 2: healed (%d -> %d), full", s.ref, health);
            s.stamina = max;
            s.exhausted = s.needHeal = false;
            s.red = 0.0f;
            s.ref = health;
            s.lowSince = 0;
        } else if (health < s.ref) {
            if (!s.lowSince) s.lowSince = tick | 1;
            else if (tick - s.lowSince >= 1000) {
                s.ref = health;
                s.lowSince = 0;
            }
        } else {
            s.lowSince = 0;
        }
        mayFill = mayFill && !s.needHeal && health > 1;
    }
    uint32_t action = 0;
    mem::Read(p + 0x10E0, action);
    const bool sprinting = Player2Sprinting();
    const bool held = sprinting || (action >= 0x50 && action <= 0x55) || action == 0x80000000 || action == 0x82 || action == 0x84;
    if (s.exhausted) {
        if (!mayFill || held) return;
        s.red += gameDt / std::max(0.1f, g_exhaustSeconds.load(std::memory_order_relaxed));
        if (s.red >= 1.0f) {
            s.red = 0.0f;
            s.exhausted = false;
            s.stamina = 0.0f;
            LOG("stamina, player 2: red arc full, refilling");
        }
        return;
    }
    if (sprinting) {
        if (!g_sprintCostOn.load(std::memory_order_relaxed) ||
            (g_sprintStrictOnly.load(std::memory_order_relaxed) && !g_strict.load(std::memory_order_relaxed)))
            return;
        s.stamina -= g_sprintCost.load(std::memory_order_relaxed) * gameDt;
        if (s.stamina <= 0.0f) ExhaustP2("emptied by the sprint");
        return;
    }
    if (held) return;
    s.stamina = std::min(max, s.stamina + g_regen.load(std::memory_order_relaxed) * gameDt);
}

// An arc from angle `from` to `to` (screen radians: 0 right, pi / 2 down), `thickness` pixels.
void Arc(ImDrawList* dl, ImVec2 c, float r, float from, float to, float thickness, ImU32 color) {
    if (std::fabs(to - from) <= 0.001f) return;
    dl->PathArcTo(c, r, from, to, std::max(8, static_cast<int>(std::fabs(to - from) * 24.0f)));
    dl->PathStroke(color, ImDrawFlags_None, thickness);
}

void DrawFor(int who);  // below: one player's bar
void Draw() {
    DrawFor(0);
    if (P2StaminaActive()) DrawFor(1);
}

// One player's bar: player 1's in the whole screen (or round his rings in the local co-op split screen), player 2's round its rings there.
void DrawFor(int who) {
    // Shown with the health ring only (user, 2026-10-29: it stayed in the pause menu and the in-game cutscenes).
    if (!g_on.load(std::memory_order_relaxed) || !actors::InGame() || (who == 0 && !Player1HudShown())) return;
    const ImVec2 screen = ImGui::GetIO().DisplaySize;
    // A left-handed character has his health ring on the left of the screen (user, 2026-10-26, Sheva: the ring at the
    // bottom left): the arc goes round that ring, the same way as Chris's (user: mirrored, it emptied the wrong way).
    // The character's own hand, not the one he holds his weapons with now ("Main inversée", the bow).
    const bool leftRing = Player1RingOnLeft();
    ImVec2 c(screen.x * (leftRing ? kLeftCentreX : kCentreX), screen.y * (leftRing ? kLeftCentreY : kCentreY));
    float r = screen.y * kRadius;
    // The health gauge's band is about 16 px wide at 1280 lines (user's screenshots, 2026-10-26).
    float thickness = std::max(3.0f, screen.y * 0.0125f * g_thickness.load(std::memory_order_relaxed));
    // The local co-op split screen (user, 2026-11-20: "the stamina stays big at the bottom right", then "not on Chris in Sheva's part"):
    // round his ring in his part, the same place in the HUD layout (the ring's centre (1041.3, 582), radius 78.4, band 10 units: the values
    // above at 16:10), and round the partner's ring in player 2's part (centre (1134.5, 463.5), its band 0.71 of the size: radius 56.4, band
    // 7.1).
    struct ArcAt {
        ImVec2 c;
        float r, thickness;
    };
    ArcAt arcs[2]{ { c, r, thickness } };
    int arcCount = who == 0 ? 1 : 0;
    float splitScale = 0.0f;
    ImVec2 at{};
    // Each ring's own centre (user, 2026-11-20: "only Chris's on Sheva's screen is perfect"; circles fitted on the rings' bands and the arcs:
    // the game's mirrored HUD is not quite the mirror of the other, the own ring 1 px left in Chris's part, 4 px left and 1 px low in Sheva's,
    // the partner's ring 3 px left in Chris's part): its own ring (1042.1, 582) / mirrored (1038.4, 581.1), the partner's (1136.5, 463.5) /
    // mirrored (1134.5, 463.5), layout units.
    const bool ownMirrored = PlayerCharacterLeftHanded(who), otherMirrored = PlayerCharacterLeftHanded(1 - who);
    if (SplitHudPoint(who, ownMirrored ? 1038.4f : 1042.1f, ownMirrored ? 581.1f : 582.0f, at, splitScale)) {
        const float k = g_thickness.load(std::memory_order_relaxed);
        const int other = 1 - who;
        arcCount = 0;
        if (PlayerHudShown(who)) arcs[arcCount++] = { at, 78.4f * splitScale, std::max(3.0f, 10.0f * splitScale * k) };
        if (PlayerHudShown(other) && SplitHudPoint(other, otherMirrored ? 1134.5f : 1136.5f, 463.5f, at, splitScale))
            arcs[arcCount++] = { at, 56.4f * splitScale, std::max(2.0f, 7.1f * splitScale * k) };
    }
    if (!arcCount) return;
    const bool exhausted = who == 0 ? g_exhausted : g_p2.exhausted;
    const float stamina = who == 0 ? g_stamina : g_p2.stamina, red = who == 0 ? g_red : g_p2.red;
    const float max = g_max.load(std::memory_order_relaxed);
    // 1000 points = the ring's lower half (as in the mod's picture), from its right end (angle 0, by the health ring's
    // side) round the bottom; more points lengthen it from there to the left and up, its origin kept (user,
    // 2026-10-26: "it grew both ways"). Filled from that right end, so it empties from left to right (user: "the wrong
    // way" before).
    const float span = std::min(6.1f, kBaseSpan * max / kBasePoints);
    const float right = 0.0f, left = span;
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    const float fill = exhausted ? red : std::clamp(stamina / max, 0.0f, 1.0f);
    const uint32_t rgb = exhausted ? 0xD21E1Eu : g_colour.load(std::memory_order_relaxed);
    // Drawn as the health gauge looks (user, 2026-10-26: "same values, yet they do not look alike"; measured on two
    // screenshots, bright and dark phase): a band dark at its edges and bright in its middle, no light core nor outer
    // glow, its middle RGB(21, 146, 13) at the bright phase and (10, 102, 6) at the dark one - a 70 % to 100 % breathing
    // (the ring sprite's period, about 1.5 s). The game passes the gauge's chosen colour through its texture, so the
    // stamina's default is the colour seen, 0x15920D.
    // In step with the game's (user: "opposite pulses"): its HUD's counter +0x1BC (about 30 a second) - the ring's glow
    // is darkest when it is 11 modulo 45 and brightest 22.5 later (sampled 2026-10-26); our own clock without a HUD.
    float phase = 0.0f;
    float counter = 0.0f;
    if (const uintptr_t cockpit = Player1Cockpit(); cockpit && mem::Read(cockpit + 0x1BC, counter) && counter == counter) {
        phase = 0.5f - 0.5f * std::cos(6.2831853f * (std::fmod(counter, 45.0f) - 11.0f) / 45.0f);
    } else {
        static const ULONGLONG start = GetTickCount64();
        phase = 0.5f + 0.5f * std::sin(static_cast<float>(GetTickCount64() - start) * 0.001f * 6.2831853f / 1.5f);
    }
    const float bright = 0.70f + 0.30f * phase;
    const float to = span * fill;
    static constexpr struct { float width, shade; } kBand[] = { { 1.0f, 0.40f }, { 0.72f, 0.75f }, { 0.42f, 1.0f } };
    for (int n = 0; n < arcCount; ++n) {
        const ArcAt& arc = arcs[n];
        Arc(dl, arc.c, arc.r, left, right, arc.thickness + 2.0f, IM_COL32(0, 0, 0, 170));
        for (const auto& b : kBand) {
            const float k = bright * b.shade;
            Arc(dl, arc.c, arc.r, right, to, arc.thickness * b.width,
                IM_COL32(static_cast<int>(((rgb >> 16) & 0xFF) * k), static_cast<int>(((rgb >> 8) & 0xFF) * k),
                         static_cast<int>((rgb & 0xFF) * k), 255));
        }
    }
}
}  // namespace

// The gates: false while the red arc fills (the trainer's melee, dodges, quick shots, parries).
bool StaminaAllows() { return !g_on.load(std::memory_order_relaxed) || !g_exhausted; }
// RE6's dodges (user, 2026-11-15: "with Endurance, not strict, RE6's dodges must work even without stamina; strict, not"): the "Dodge
// RE6" style, the slide, the ground's rolls and back dash, the getups, the ground back roll - refused while the red arc fills only with
// "Endurance stricte".
bool StaminaAllowsRe6Dodge() { return StaminaAllows() || !g_strict.load(std::memory_order_relaxed); }

// player.cpp: "Soigner le joueur 1" (a heal for the stamina, whatever the dying state).
void StaminaTrainerHeal() { g_trainerHeal = true; }
// player.cpp: "Vie max du joueur 1" scaled his health (no heal).
void StaminaHealthRescaled() { g_healthRescaled = true; }

// time_speed.cpp: "Vitesse du temps" may slow the game: 25 % of the stamina at least when the slow motion costs.
bool StaminaAllowsSlowMotion() {
    if (!g_on.load(std::memory_order_relaxed) || !g_slowCostOn.load(std::memory_order_relaxed) || !actors::InGame())
        return true;
    return !g_exhausted && g_stamina > kSlowFloor * g_max.load(std::memory_order_relaxed);
}

// "Endurance stricte": the game's melee prompts and the RE7 parry refused while the red arc fills, and costing.
bool StaminaStrict() { return g_on.load(std::memory_order_relaxed) && g_strict.load(std::memory_order_relaxed); }
// action_log.cpp: the game's melee prompts hidden and refused while the red arc fills - "Endurance stricte", or "Endurance : cacher les prompts
// de mêlée" without it (user, 2026-11-12).
std::atomic<bool> g_hidePrompts{ false };
bool StaminaHidesPrompts() {
    return g_on.load(std::memory_order_relaxed) && (g_strict.load(std::memory_order_relaxed) || g_hidePrompts.load(std::memory_order_relaxed));
}

namespace {
// The last payment (user, 2026-11-15: "an action that does not happen must not cost stamina": wesker_moves.cpp gives it back when its
// move ends cut before it could strike).
struct Paid {
    DWORD tick = 0;
    float cost = 0.0f, before = 0.0f;
    bool exhausted = false;  // it emptied the stamina (the red arc started by it)
};
Paid g_paid;

// A move's cost; at 0 the red arc starts. Once per move: a swapped move pressed on a game prompt would pay at the press
// and at its start.
void Spend(float cost) {
    if (!g_on.load(std::memory_order_relaxed) || g_exhausted) return;
    const DWORD now = GetTickCount();
    if (now - g_lastSpend.load() < 300) return;
    g_lastSpend = now;
    g_paid = { now ? now : 1, cost, g_stamina, false };
    g_stamina -= cost;
    if (g_stamina <= 0.0f) {
        Exhaust("empty");
        g_paid.exhausted = true;
    }
}
}  // namespace

// The trainer's free melee moves, dodges, RE6 / throw parries.
void StaminaSpend() { Spend(g_costTrainer); }
// wesker_moves.cpp: the last payment's time (0: none), and that payment given back if it is still the last (a move cut before its blow).
DWORD StaminaLastSpendTick() { return g_paid.tick; }
bool StaminaRefund(DWORD tick) {
    if (!tick || g_paid.tick != tick || !g_on.load(std::memory_order_relaxed)) return false;
    if (g_paid.exhausted) {
        if (!g_exhausted) return false;  // its red arc already over
        g_exhausted = false;
        g_red = 0.0f;
        g_stamina = g_paid.before;
    } else {
        g_stamina = std::min(g_max.load(std::memory_order_relaxed), g_stamina + g_paid.cost);
    }
    LOG("stamina: %.0f given back (an action that did not happen)%s", g_paid.cost, g_paid.exhausted ? ", its red arc cancelled" : "");
    g_paid = {};
    g_lastSpend = 0;
    return true;
}
// A free melee move's own cost (melee_tuning.cpp's table).
void StaminaSpendCost(float cost) { Spend(cost); }
// "Endurance stricte": a game melee prompt pressed - its move's own cost (the free melee table's "Coût"; user, 2026-11-12: "you only put
// the sliders on the trainer's blows, not the native ones: I cannot set how much stamina they cost in strict mode, nor when I call them from
// the free melee") once its action starts (Player1NativeMoveId, within 0.6 s), else the prompts' cost. Not when a swapped move paid at its
// start meanwhile (a melee swap: the trainer's move in its place).
std::atomic<DWORD> g_nativePress{ 0 };
void StaminaSpendNative() {
    const DWORD now = GetTickCount();
    g_nativePress = now ? now : 1;
}
void TickNativeCost() {
    const DWORD at = g_nativePress.load();
    if (!at) return;
    if (static_cast<int32_t>(g_lastSpend.load() - at) >= 0) {  // paid by its swapped move
        g_nativePress = 0;
        return;
    }
    const uintptr_t p = actors::InGame() ? actors::Player(0) : 0;
    uint32_t action = 0;
    const std::string id = p && mem::Read(p + 0x10E0, action) ? Player1NativeMoveId(p, action) : std::string();
    const bool late = GetTickCount() - at > 600;
    if (id.empty() && !late) return;
    g_nativePress = 0;
    const float own = id.empty() ? -1.0f : MoveCostOf(id);
    Spend(own >= 0.0f ? own : g_costNative.load());
    if (own >= 0.0f) LOG("stamina: the game's %s pays its own cost, %.0f", id.c_str(), own);
}
// RE6's techniques (to come).
void StaminaSpendRe6() { Spend(g_costRe6); }
// The RE6 parry's counter.
void StaminaSpendRe6Counter() { Spend(g_costRe6Counter); }
// Wesker's guard, the RE7 parry ("Endurance stricte").
void StaminaSpendRe7Guard() { Spend(g_costRe7Guard); }
// A trainer dodge started (user, 2026-11-09: "with Endurance the refill held during the animation, with strict stamina its cost; a slider on
// each dodge's option, at its lowest below 0 the refill held only"): free with "Endurance" (RefillHeld while it plays), its option's
// points with "Endurance stricte" (below 0: free there too).
// movement.cpp's upper overlay: RE6's stamina-out pose while the red arc fills.
bool Player1StaminaOutPose() {
    return g_on.load(std::memory_order_relaxed) && g_re6Pose.load(std::memory_order_relaxed) && g_exhausted;
}

void StaminaSpendDodge(float cost) {
    if (cost >= 0.0f && g_strict.load(std::memory_order_relaxed)) Spend(cost);
}

// Player 2's (local co-op): false while its red arc fills (its sprint, its dodges).
bool StaminaAllowsP2() { return !P2StaminaActive() || !g_p2.exhausted; }
// Its dodge's cost with "Endurance stricte" (once per 300 ms, as player 1's).
void StaminaSpendDodgeP2(float cost) {
    if (cost < 0.0f || !g_strict.load(std::memory_order_relaxed) || !P2StaminaActive() || g_p2.exhausted) return;
    const DWORD now = GetTickCount();
    if (now - g_p2.lastSpend < 300) return;
    g_p2.lastSpend = now;
    g_p2.stamina -= cost;
    if (g_p2.stamina <= 0.0f) ExhaustP2("empty");
}

void RegisterStamina() {
    OnFrame(Tick);
    OnFrame(TickP2);
    OnHud(HudKind::Hud, Draw);
    Feature& on = Add({ .id = "player.stamina", .name = "Endurance",
                        .help = "Chaque coup de mêlée libre ou parade (RE6, projection ; pas la parade au "
                                "couteau ni la garde de Wesker) du trainer coûte de l'endurance (arc autour de "
                                "l'anneau de vie ; coûts réglables ci-dessous). À 0, un arc rouge se remplit : jusqu'à ce qu'il soit plein, ni "
                                "mêlée, ni esquive (celles de RE6 restent possibles, sauf avec « Endurance stricte »), ni tir rapide, ni "
                                "parade du trainer (la parade au couteau reste possible avec « Parade au couteau sans endurance »), ni "
                                "roulade au sol, et "
                                "Chris prend sa pose blessée. Les esquives du trainer (la glissade, les plongées et les "
                                "mouvements au sol de RE6 compris), les mêlées et esquives du jeu, la garde de Wesker, les "
                                "roulades au sol et les luttes ne coûtent rien mais arrêtent le remplissage pendant leur "
                                "animation (avec « Endurance stricte », chaque esquive du trainer coûte son curseur, dans "
                                "Mêlée > Dodge). Mourant : endurance vide, et l'arc rouge attend un soin (tant que la vie est à "
                                "1). Un soin remplit l'endurance. Le curseur règle le nombre de points (et la longueur de "
                                "l'arc).",
                        .category = "Joueur", .kind = Kind::Toggle,
                        .set = [](bool on) {
                            if (on && !EnsurePauseMenuWatch()) return false;
                            if (on && !EnsureCockpitWatch()) LOG("stamina: no HUD hook, its own pulse");
                            if (on && !EnsureInjuredHook()) LOG("stamina: no injured pose");
                            g_on = on;
                            return true;
                        },
                        .available = [] { return game::IsSupported(); },
                        .value = 1000, .valueMin = 500, .valueMax = 4000, .valueFormat = "%.0f pts" });
    Feature* const onFeature = &on;
    on.tick = [onFeature] { g_max.store(onFeature->value, std::memory_order_relaxed); };
    struct Slider {
        const char* id;
        const char* name;
        const char* help;
        float value, min, max;
        const char* format;
        std::atomic<float>* target;
    };
    static const Slider kSliders[] = {
        { "player.stamina_regen", "Endurance : vitesse de remplissage", "Points d'endurance regagnés par seconde.", 150, 10,
          1000, "%.0f pts/s", &g_regen },
        { "player.stamina_delay", "Endurance : durée de la barre rouge",
          "Temps que met l'arc rouge à se remplir quand l'endurance est vide (rien n'est possible pendant ce temps).", 3,
          0.5f, 15, "%.1f s", &g_exhaustSeconds },
        { "player.stamina_thickness", "Endurance : épaisseur", "Épaisseur de l'arc (1 = celle de départ).", 1.0f, 0.3f,
          3.0f, "x%.2f", &g_thickness },
        { "player.stamina_cost", "Endurance : coût des actions du trainer",
          "Points retirés par coup de mêlée libre, tir rapide ou parade-projection du trainer (les esquives ont chacune "
          "leur curseur, dans Mêlée > Dodge, pour l'endurance stricte).", 500, 0,
          2000, "%.0f pts", &g_costTrainer },
        { "player.stamina_cost_native", "Endurance : coût des prompts du jeu (stricte)",
          "Avec « Endurance stricte » : points retirés par prompt de corps à corps du jeu.", 200, 0, 2000, "%.0f pts",
          &g_costNative },
        { "player.stamina_cost_re6_counter", "Endurance : coût du contre RE6",
          "Points retirés par parade RE6 (le contre de Chris).", 500, 0, 2000, "%.0f pts", &g_costRe6Counter },
        { "player.stamina_cost_re7_guard", "Endurance : coût de la garde RE7 (stricte)",
          "Avec « Endurance stricte » : points retirés par garde de Wesker (parade RE7). Sans elle, la garde est "
          "gratuite.", 200, 0, 2000, "%.0f pts", &g_costRe7Guard },
        { "player.stamina_cost_re6", "Endurance : coût des techniques RE6",
          "Pour les techniques et animations de RE6 à importer (sans effet pour l'instant).", 500, 0, 2000, "%.0f pts",
          &g_costRe6 },
    };
    for (const Slider& s : kSliders) {
        Feature& f = Add({ .id = s.id, .name = s.name, .help = s.help, .category = "Joueur", .kind = Kind::Toggle,
                           .set = [](bool) { return true; },
                           .available = [] { return game::IsSupported(); },
                           .value = s.value, .valueMin = s.min, .valueMax = s.max, .valueFormat = s.format,
                           .defaultOn = true });
        Feature* const fp = &f;
        std::atomic<float>* const target = s.target;
        f.tick = [fp, target] { target->store(fp->value, std::memory_order_relaxed); };
    }
    Add({ .id = "player.stamina_strict", .name = "Endurance stricte",
          .help = "En plus de l'endurance : les prompts de corps à corps du jeu et la garde de Wesker (parade RE7) "
                  "coûtent aussi de l'endurance (la colonne « Coût » de la mêlée libre, sinon leurs curseurs de coût), et sont refusés "
                  "(et cachés) tant que l'arc rouge se remplit (pas l'agenouillement ni l'injection de Wesker). Chaque esquive du trainer (glissade, plongées et mouvements au "
                  "sol de RE6 compris) coûte les points de son curseur (Mêlée > Dodge ; tout à gauche, « blocage seul » : elle "
                  "arrête seulement le remplissage). Les esquives du jeu restent libres.",
          .category = "Joueur", .kind = Kind::Toggle,
          .set = [](bool on) {
              if (on && !EnsurePromptPressHook()) return false;
              g_strict = on;
              return true;
          },
          .available = [] { return game::IsSupported(); } });
    Add({ .id = "player.stamina_hide_prompts", .name = "Endurance : cacher les prompts de mêlée",
          .help = "Sans « Endurance stricte » : les prompts de corps à corps du jeu sont cachés (et refusés) tant que l'arc rouge se "
                  "remplit ; ils restent gratuits le reste du temps. Avec « Endurance stricte », ils sont toujours cachés sans "
                  "endurance. Pas l'agenouillement ni l'injection de Wesker.",
          .category = "Joueur", .kind = Kind::Toggle,
          .set = [](bool on) {
              if (on && !EnsurePromptPressHook()) return false;
              g_hidePrompts = on;
              return true;
          },
          .available = [] { return game::IsSupported(); } });
    Add({ .id = "player.stamina_pose_re6", .name = "Endurance : pose d'épuisement de RE6",
          .help = "Tant que l'arc rouge se remplit, au lieu de la pose blessée : le haut du corps prend la pose d'épuisement "
                  "de RE6 (à bout de souffle), à l'arrêt et en se déplaçant (au rythme de ses jambes). Les jambes et la "
                  "vitesse restent celles du jeu. Le fichier vient de tools/import_re6_motions.py.",
          .category = "Joueur", .kind = Kind::Toggle,
          .set = [](bool on) {
              if (on && !EnsureSetMotionHook()) LOG("stamina: no SetMotion hook, the game's own leg layer will flash");
              g_re6Pose = on;
              return true;
          },
          .available = [] { return game::IsSupported(); } });
    Feature& sprint = Add({ .id = "player.stamina_sprint", .name = "Endurance : coût du sprint",
                            .help = "Cochée : le sprint du trainer retire ces points d'endurance par seconde (avec « seulement en "
                                    "mode strict », seulement avec « Endurance stricte »). Décochée : il ne coûte rien. Dans tous les "
                                    "cas, l'endurance ne remonte pas pendant le sprint, et pas de sprint tant que l'arc rouge se remplit.",
                            .category = "Joueur", .kind = Kind::Toggle,
                            .set = [](bool on) {
                                g_sprintCostOn = on;
                                return true;
                            },
                            .available = [] { return game::IsSupported(); },
                            .value = 150, .valueMin = 10, .valueMax = 1000, .valueFormat = "%.0f pts/s",
                            .subLabel = "seulement en mode strict" });
    Feature* const sp = &sprint;
    sprint.tick = [sp] {
        g_sprintCost.store(sp->value, std::memory_order_relaxed);
        g_sprintStrictOnly.store(sp->sub, std::memory_order_relaxed);
    };
    Feature& slowMotion = Add({ .id = "player.stamina_slow_motion", .name = "Endurance : le ralenti consomme",
                                .help = "Cochée : le ralenti de « Vitesse du temps » (curseur sous 1) retire ces points "
                                        "d'endurance par seconde, sans remplissage pendant ce temps ; il s'arrête tout seul "
                                        "à 25 % de l'endurance et ne peut pas être lancé en dessous.",
                                .category = "Joueur", .kind = Kind::Toggle,
                                .set = [](bool on) {
                                    g_slowCostOn = on;
                                    return true;
                                },
                                .available = [] { return game::IsSupported(); },
                                .value = 50, .valueMin = 5, .valueMax = 500, .valueFormat = "%.0f pts/s" });
    Feature* const sm = &slowMotion;
    slowMotion.tick = [sm] { g_slowCost.store(sm->value, std::memory_order_relaxed); };
    Feature& colour = Add({ .id = "player.stamina_color", .name = "Endurance : couleur",
                            .help = "Couleur de l'arc d'endurance (l'arc rouge de l'épuisement garde la sienne). Décochée : "
                                    "le vert de la jauge de vie.",
                            .category = "Affichage", .kind = Kind::Toggle,
                            .available = [] { return game::IsSupported(); },
                            .value = static_cast<float>(0x15920D), .color = true });
    Feature* const cp = &colour;
    colour.set = [cp](bool on) {
        g_colour = on ? static_cast<uint32_t>(cp->value) : 0x15920Du;
        return true;
    };
    colour.tick = [cp] { g_colour.store(static_cast<uint32_t>(cp->value), std::memory_order_relaxed); };
}
}  // namespace features
