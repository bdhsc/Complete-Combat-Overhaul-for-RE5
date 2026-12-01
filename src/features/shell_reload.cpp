// Shell-by-shell reloads (user, 2026-11-01: "the pump shotgun holds 20 shells in Mercenaries, but whatever is missing
// Chris always puts two in and pumps: one shell used, one inserted; twenty missing, twenty insertions before the pump";
// "each shell inserted adds 1: interrupted after 5, the gun has 5 more, not the whole magazine as in the original").
// The reload (player action 0x1F, update VA 0xC8AC30) starts its motions on layers 0-5 (the Ithaca: 0x520, 0x521,
// 0x51F, 0x549, 0x54A, 0x548, layer 0 at 0.8 of the others' pace) and the gun its own (its layer 0, motion 4); at the
// layer 0 frame of the weapon parameter +0x20 (VA 0x11B5170 + (item & 0xFF) * 0x140) its step VA 0xC728C0 (vtable
// +0x28, state +0x14 == 1) fills the magazine at once: capacity (getter RVA 0x84C050) - count, clamped to the reserve
// and taken from it (not with "Recharger sans réserve", ammo.cpp). Recorded on the Ithaca (layer 1 frames, the left
// hand in the chest's frame): the hand leaves the fore-end 0-10, takes a shell 10-28 (se_pl00 0x46 at 25), pushes it
// in 28-76 (0x93 at 68), takes and pushes the second 76-115 (the gun's se_wp04 0xB at 89), goes back to the fore-end
// 115-145, pumps 145-160, ends at 179; at 115 the hand is where it was at 76 (2 cm). So the game's fill is refused,
// each push gives one shell (the step called with the capacity read as count + 1: the game's own clamp, reserve and
// infinite rules), and the 76-115 cycle is played again while shells are missing, or skipped when the first one filled
// the magazine (each reload layer started again at its matching frame through the player's SetMotion, vtable +0x1E4,
// blend 4 frames; the gun's own motion given its frame (+0x18): its SetMotion, VA 0xB96130, faulted on every jump at
// re5dx9+0x22C44, caught - a game crash came later). A new press of the aim button stops the reload (user: "now that
// it is longer, cancel it, not to be locked"): the reload's cancel flag 0x20000000 (VA 0xB5C350, as its own state 2)
// then the aim begin 0x1B asked; the shells in stay.
#include "common/actors.hpp"
#include "common/features.hpp"
#include "common/game.hpp"
#include "common/log.hpp"
#include "common/mem.hpp"
#include "hooks/hooks.hpp"

#include <windows.h>
#include <MinHook.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <mutex>

namespace features {
bool EnsureMagazineCapHook();                       // fire_rate.cpp
bool GameButtonHeld(int button, int pad);           // quick_knife.cpp
bool Player1AimHeld(bool knifeToo);                 // movement.cpp: the aim held, the pad's too (its held mask)
int Player1Pad();                                   // movement.cpp
void SetMagazineCap(uintptr_t record, int cap);     // fire_rate.cpp: the record's capacity read as at most `cap`
int MagazineOfRecord(uintptr_t record, int getter); // fire_rate.cpp: the record's max when bigger than the getter (Mercenaries)
int ShellsPerPush(uint16_t item);                   // fire_rate.cpp: the weapon table's "Cartouches par geste"
bool WeaponBankIsIthaca(uintptr_t p);               // quick_knife.cpp: the Ithaca M37's list in the weapon bank
bool ChamberFillBegin(uintptr_t record);            // fire_rate.cpp: its round in the chamber read as one more
void ChamberFillEnd();
bool ChamberOptionOn();                             // fire_rate.cpp: "Balle dans la chambre (+1)" on
uint32_t TacticalReloadMotion(uint16_t index, bool quiet);  // re6_motions.cpp: re4r_reloads.lmt's motion on player 1
bool OwnSetMotionCall();                            // movement.cpp: the trainer's own SetMotion under way (this thread)
int Re6GroundState();                               // wesker_moves.cpp: 0 up, 1 lying, 2 ducked, 3 sliding
bool UseCameraCopyCave(bool on);                    // camera.cpp: its view copy cave used (game thread, after the joints are built)
int MakeItemCopy(uintptr_t player, uint16_t id, uintptr_t* unit);  // inventory.cpp: a hidden copy of an item (its record; -1 failed)
bool RemoveItemCopy(uintptr_t player, int record);  // inventory.cpp
bool SetMagazineCopyUnit(uintptr_t unit);           // player.cpp: the copy put where the gun in hand is, drawn (0: none)
uintptr_t DualUnit();                               // player.cpp: the dual pistols' left gun (0: none)

namespace {
constexpr uint32_t kReloadAction = 0x1F;
constexpr int kReloadLayers = 6;   // the reload's motions: layers 0..5
constexpr float kBlend = 4.0f;     // frames of the restart's blend
constexpr int kAimButton = 0x0C;
constexpr uint32_t kAimBegin = 0x1B, kCancelFlag = 0x20000000;

struct ShellWeapon {
    uint16_t item;
    int layer;                 // the layer the frames below are told in
    float firstShell;          // the first push ends: +1
    float cycleFrom, cycleTo;  // one more shell's cycle (the hand at the same place at both ends)
    float cycleShell;          // its push ends: +1
    // A second push after the cycle that gives the last round (the S75): the cycle is looped while more than one push
    // is missing, and skipped (cycleFrom -> cycleTo) when one push is enough: the second push gives it.
    float lastShell = 0.0f;
    // Four rounds natively (the revolvers, user 2026-11-04: "it puts four in natively: cut for one, two and three"):
    // the frames each round goes in (the first = firstShell, the third = cycleShell inside the cycle), and after the
    // first one, the jumps that skip the next ones when only R more pushes are needed (R = 0, 1, 2; from -> to).
    float shellAt[4] = {};
    float skipFrom[3] = {}, skipTo[3] = {};
};
constexpr ShellWeapon kShellWeapons[] = {
    // Ithaca M37 (recorded again 2026-11-12, research/shell_reload/ithaca_reload.txt, its layers all at one pace; user: "the loop less
    // clean than the M3's: at the end of the second shell, when the loop starts, it goes a little towards the pump"): the left hand takes
    // a shell at the hip 13-26, pushes it at the port 47-62, takes the second 65-79 (at the hip), pushes it 86-108, then up to the
    // fore-end 112-125 and the pump. 76 / 115 had the hand at the hip against the hand already 40 cm up towards the pump; 55.0 / 98.0 are
    // the same moment of the two pushes (right hand 2.2 cm, left 4.2 cm apart, speeds within 0.8 cm a frame): the second push is the cycle.
    { 0x0104, 1, 54.0f, 55.0f, 98.0f, 96.0f },
    // M3: the left hand (layer 1, at the pace of layer 0) pushes its first shell 48-60, takes the second 63-74, pushes
    // it 86-92, leaves 95-108 for the fore-end: the hands at 62 and 90.6 are 3 cm apart (the Ithaca's 76 / 115 put them
    // some 40 cm apart there: "a small jump after the first two", user).
    { 0x0116, 1, 58.0f, 62.0f, 90.6f, 88.0f },
    // S75 (recorded 2026-11-04, reload_rec3.py, all its layers at one pace; pictures every 3 frames of a native
    // reload): the right hand fetches the rounds at the belt 29-62, holds them up 62-82, pushes the first 86-111 (the
    // game's fill at 90.8), presses the second 112-139 (in sight under the hand at 114), then 142-171 and the bolt
    // 174-205 (user: "the second gesture is a second round, as the Ithaca's: one missing, cut the second; two, native;
    // more, loop the first part one time less"). At 111.3 both hands are back where they were at 82.3 (right 1.7 cm,
    // left 2.3 cm): the first push is the cycle. One missing: the cycle skipped, the second press gives it (cutting the
    // second press itself left 7 cm jumps; skips at 113 and 139 left the second round in sight, user).
    { 0x0105, 1, 89.0f, 82.3f, 111.3f, 89.0f, 125.0f },
    // Hydra (recorded 2026-11-04 with pictures every 3 frames; always its own reload list, quick_knife.cpp
    // HydraReloadBank; every layer and the gun at one pace): opened 0-49, the spent shells thrown 66-70 while the left
    // hand takes the first round at the hip 53-75, puts it in 78-104 (at the breech from 94, the game's fill at 98), takes
    // the second 103-123, puts it in 126-147 (another barrel: the left hand 8 cm from where the first went), closes
    // 150-186. User: "the same as the S75: two rounds natively". 95.0 and 143.1 are the same moment of the two puts
    // (right hand 4.0 cm, left 7.8 cm apart, both at the same speeds): the second put is the cycle, as the Ithaca's.
    { 0x0119, 1, 94.0f, 95.0f, 143.1f, 142.0f },
    // Jail Breaker (recorded 2026-11-04, capacity 5 here, its own reload list, every layer and the gun at one pace; the
    // game's fill at 62): the left hand takes a shell at the hip 8-35, puts it in the drum 51-58, takes the second 65-80,
    // puts it in 87-96, then the fore-end and the aim 103-160 (pictures every 3 frames). 62.5 and 101.0 are the hand
    // leaving the drum after each (right 2.8 cm, left 7.5 cm, equal speeds): the second put is the cycle.
    { 0x0117, 1, 57.0f, 62.5f, 101.0f, 95.0f },
    // M29 (recorded 2026-11-04, capacity 6, the game's fill at 91, every layer and the gun at one pace; pictures every 3
    // frames): opened 0-10, the left hand takes the rounds at the belt 10-48 while the right flicks the cylinder out,
    // puts a round in at 87-91, 111-115, 135-142 and 158-164 (each the left hand down onto the cylinder), closes and
    // aims 165-201. User: "four rounds natively; cut for one, two and three". 129.5 and 155.0 are the same moment of the
    // third and fourth gestures (right hand 0.3 cm, left 4.0 cm, equal speeds): the third gesture is the cycle. After
    // the first round: 101.0 -> 165.0 skips the three others (right 3.5 cm, left 5.4 cm), 112.0 -> 160.0 the second and
    // third (2.4 / 7.6 cm), 97.0 -> 124.5 the second (2.8 / 5.5 cm).
    { 0x010B, 1, 90.0f, 129.5f, 155.0f, 140.0f, 0.0f, { 90.0f, 114.0f, 140.0f, 162.0f }, { 101.0f, 112.0f, 97.0f },
      { 165.0f, 160.0f, 124.5f } },
    // S&W M500 (recorded 2026-11-04, capacity 5, research/shell_reload/m500_reload.txt): the M29's motion (the hands
    // within 2 cm of it from frame 10 to 170; its end 10 frames shorter), so the M29's frames.
    { 0x011B, 1, 90.0f, 129.5f, 155.0f, 140.0f, 0.0f, { 90.0f, 114.0f, 140.0f, 162.0f }, { 101.0f, 112.0f, 97.0f },
      { 165.0f, 160.0f, 124.5f } },
};

const ShellWeapon* ShellWeaponOf(uint16_t item) {
    for (const ShellWeapon& w : kShellWeapons)
        if (w.item == item) return &w;
    return nullptr;
}

struct ShellRun {
    uintptr_t player = 0;
    const ShellWeapon* weapon = nullptr;
    uintptr_t record = 0, gun = 0;
    uint32_t motions[kReloadLayers]{};
    uint32_t gunMotion = 0;
    float last = 0.0f;
    int pushed = 0;
    bool dry = false;  // a push gave nothing: no shell left
    bool aimHeld = false;  // the aim button, last tick (player 1)
    bool cancelled = false;
};
ShellRun g_runs[2];
std::atomic<bool> g_shellOn{ false };
// Shells each push puts in (user, 2026-11-01: "how many each insertion puts in at once, 1 to 10, 1 by default; with
// one missing and 10 set, only one", then "in the weapon table, per weapon"): the weapon table's column; the
// capacity is read as count + n, the game's own fill clamps to the real capacity and the reserve.
bool g_ownFill = false;  // game thread: our own call of the step

uintptr_t Layer(uintptr_t unit, int n) { return unit + 0x380 + 0xE0 * n; }
float LayerFrame(uintptr_t unit, int n) {
    float f = -1.0f;
    mem::Read(Layer(unit, n) + 0x18, f);
    return f;
}
uint32_t LayerMotion(uintptr_t unit, int n) {
    uint32_t m = 0;
    mem::Read(Layer(unit, n) + 4, m);
    return m & 0xFFFF;
}

uintptr_t ReloadActionOf(uintptr_t p) {
    uintptr_t table = 0, action = 0;
    if (!mem::Read(p + 0x10DC, table) || !table || !mem::Read(table + 4 * kReloadAction, action)) return 0;
    return action;
}

uintptr_t HeldRecord(uintptr_t p, uint16_t* item, uintptr_t* unit) {
    uintptr_t held = 0;
    if (!mem::Read(p + 0x2634, held) || !held) return 0;
    for (int k = 0; k < 24; ++k) {
        const uintptr_t record = p + 0x21A4 + 0x30 * k;
        uintptr_t u = 0;
        uint32_t id = 0;
        if (mem::Read(record + 0x2C, u) && u == held && mem::Read(record + 4, id)) {
            *item = static_cast<uint16_t>(id & 0xFFFF);
            *unit = held;
            return record;
        }
    }
    return 0;
}

int Count(uintptr_t record) {
    int32_t n = 0;
    mem::Read(record + 8, n);
    return n;
}

int GetterCapacity(uintptr_t p, uintptr_t record) {
    using CapacityFn = int(__fastcall*)(void* manager, void* edx, uintptr_t record);
    __try {
        return reinterpret_cast<CapacityFn>(mem::Rva(0x84C050))(reinterpret_cast<void*>(p + 0x21A0), nullptr, record);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

// The getter, or the record's max when bigger (Mercenaries sets its weapons' magazine there: No Mercy's Ithaca stopped at 6 of 20).
int Capacity(uintptr_t p, uintptr_t record) { return MagazineOfRecord(record, GetterCapacity(p, record)); }

bool Missing(const ShellRun& r) { return !r.dry && Count(r.record) < Capacity(r.player, r.record); }

// Tactical reloads (user, 2026-11-16: "the tactical reloads come from RE9, but the MP5 takes RE4 remake's LE5 reload"; "only the reloads
// used with rounds left in the weapon: empty, RE5's native ones"; "with the +1 in the chamber option, other animations for a different
// count"): with "Balle dans la chambre (+1)" on and rounds left at the reload's start, player 1's upper-body layers 0-2 (the reload's
// 0x520 / 0x521 / 0x51F of the weapon's list in bank 5) play another game's reload (DataDir\motions\re4r_reloads.lmt), all three at speed
// 1; the legs 3-5, the hand 6 and the walk 7 stay the game's. The game's fill (at its own motion's frame, the weapon parameter +0x20: the
// MP5's 116 of 180) is refused and made at our motion's magazine-in frame (its chambered round counted); the action still ends with
// layer 0's motion. The gun's own reload motion (its layer 0) is held at speed 0 and given the frame matching ours.
struct TacticalWeapon {
    uint16_t item;
    uint16_t slot;       // tactical_reloads.lmt
    float fill;          // the magazine in (our frame)
    float cancel;        // from there the reload may be cut (its hands back on the gun)
    float gun[10][2];    // our frame -> the part (0-1) of the gun's own reload motion (piecewise linear; each handgun's own length)
};
constexpr TacticalWeapon kTacticalWeapons[] = {
    // MP5 with the LE5's reload (231 f; its left hand in the right hand's frame, scratchpad hands_track.py): on the fore-grip 0-10, takes the
    // magazine 25-45, to the belt 50-85, back 90-125, pushes the new one in 130-150, to the gun's side 160-185, back on the fore-grip
    // 190-215. The MP5's own motion (wp13 motion 4, 180 f, read from uWp13.arc): closed 0-25, its handle back from 30 (snapped there at
    // once: Leon does not work it first), the magazine out 45-50 with the hand to the belt 50-65, back 65-90, seated 90-120, the handle
    // forward 150-155.
    { 0x0113, 0, 148.0f, 205.0f,
      { { 0.0f, 0.0f }, { 40.0f, 24.0f / 180 }, { 41.0f, 44.0f / 180 }, { 47.0f, 50.0f / 180 }, { 70.0f, 65.0f / 180 }, { 135.0f, 88.0f / 180 },
        { 150.0f, 120.0f / 180 }, { 160.0f, 146.0f / 180 }, { 175.0f, 156.0f / 180 }, { 231.0f, 179.0f / 180 } } },
    // The handguns with RE9 Leon's tactical reload (user, 2026-11-17: "the reloads with rounds left in the pistol, as the MP5"; ch0100_Handgun00H
    // 1200_Reload, 313 frames; his left hand in the gun's frame, research/re9/mag_hand.py: away to the belt for the new magazine 10-35, under
    // the well 40-70, 13-16 cm down with the old one 75-100, pushed up to the grip's foot at 108, over the slide 140-160, away to stow the
    // old one 165-235, the grip again from 250). The M92F's own reload (wp02 motion 4, 102 frames, as the player's 0x20): the magazine in
    // 0-20, out 20-25, carried 25-35, at the well 35-50, seated 55 with the slide's nudge, still to its end - kept in the gun outside our
    // 68-108, where Chris's left hand carries it (TacticalMagazineFrame); the fill as it goes in.
};
// RE8's third-person tactical reloads (user, 2026-11-18; tactical_reloads.lmt 3-6, research/re8_anims/NOTES.md). The RE5 guns' own reload
// (motion 4, 170 frames, research/re8_anims/gun_reload.py): the old magazine thrown out 5-30, the new one carried in 35-80 and seated at 85,
// the bolt 120-130 (never reached: a tactical reload keeps the round chambered). Ethan's left hand in the gun's frame (research/re9/
// mag_hand.py): the V61 takes the old magazine 10-40, the belt 50-75, the new one in at 95-115, the grip from 125; the Dragoon 20-35, the belt
// 60-70, in at 90-110, the fore-grip from 130; the WCX 10-20, in at 50-60, the old one stowed 105-125, the fore-grip from 135; the SYG-12
// 20-35, the belt 40-60, in at 85-115, the fore-grip from 135.
constexpr TacticalWeapon kRe8Tactical[] = {
    { 0x0103, 3, 110.0f, 125.0f,  // VZ61 <- V61
      { { 0.0f, 0.0f }, { 25.0f, 5.0f / 170 }, { 45.0f, 30.0f / 170 }, { 85.0f, 35.0f / 170 }, { 110.0f, 85.0f / 170 },
        { 149.0f, 100.0f / 170 }, { 149.0f, 100.0f / 170 }, { 149.0f, 100.0f / 170 }, { 149.0f, 100.0f / 170 }, { 149.0f, 100.0f / 170 } } },
    { 0x011D, 4, 100.0f, 130.0f,  // AK-74 <- Dragoon
      { { 0.0f, 0.0f }, { 20.0f, 5.0f / 170 }, { 40.0f, 25.0f / 170 }, { 80.0f, 35.0f / 170 }, { 100.0f, 85.0f / 170 },
        { 150.0f, 100.0f / 170 }, { 150.0f, 100.0f / 170 }, { 150.0f, 100.0f / 170 }, { 150.0f, 100.0f / 170 }, { 150.0f, 100.0f / 170 } } },
    { 0x0109, 5, 60.0f, 135.0f,  // SIG 556 <- WCX
      { { 0.0f, 0.0f }, { 8.0f, 5.0f / 170 }, { 22.0f, 25.0f / 170 }, { 40.0f, 35.0f / 170 }, { 60.0f, 85.0f / 170 },
        { 155.0f, 100.0f / 170 }, { 155.0f, 100.0f / 170 }, { 155.0f, 100.0f / 170 }, { 155.0f, 100.0f / 170 }, { 155.0f, 100.0f / 170 } } },
    { 0x0109, 6, 98.0f, 135.0f,  // SIG 556 <- SYG-12 (the choice ammo.tactical_sig)
      { { 0.0f, 0.0f }, { 20.0f, 5.0f / 170 }, { 40.0f, 25.0f / 170 }, { 75.0f, 35.0f / 170 }, { 98.0f, 85.0f / 170 },
        { 146.0f, 100.0f / 170 }, { 146.0f, 100.0f / 170 }, { 146.0f, 100.0f / 170 }, { 146.0f, 100.0f / 170 }, { 146.0f, 100.0f / 170 } } },
    // RE9's (user, 2026-11-19; tactical_reloads.lmt 7-8): Leon's left hand with the Clatter carbine (268 frames) takes the old magazine
    // at 30, the belt at 45, the new one in at 105-120, the old one stowed 135-165, the fore-grip from 195; with the automatic sniper rifle
    // (361 frames) the new magazine from the belt 30-45, swapped at the well at 60, the fore-grip 75-120, the old one stowed 150-180, the
    // fore-grip from 210 (then still to the end). The PSG1's own reload (wp1c motion 4): its magazine out 10-25, far 25-45, seated at 60,
    // the bolt 130-140; the Dragunov's (wp20) as the rifles' (out 5-20, seated 85, bolt 120-130).
    { 0x0109, 7, 115.0f, 195.0f,  // SIG 556 <- RE9's Clatter carbine (the choice's third)
      { { 0.0f, 0.0f }, { 20.0f, 5.0f / 170 }, { 40.0f, 25.0f / 170 }, { 90.0f, 35.0f / 170 }, { 115.0f, 85.0f / 170 },
        { 267.0f, 100.0f / 170 }, { 267.0f, 100.0f / 170 }, { 267.0f, 100.0f / 170 }, { 267.0f, 100.0f / 170 }, { 267.0f, 100.0f / 170 } } },
    { 0x011C, 8, 60.0f, 210.0f,  // PSG1 <- RE9's automatic sniper rifle
      { { 0.0f, 0.0f }, { 45.0f, 10.0f / 170 }, { 55.0f, 45.0f / 170 }, { 60.0f, 60.0f / 170 }, { 360.0f, 100.0f / 170 },
        { 360.0f, 100.0f / 170 }, { 360.0f, 100.0f / 170 }, { 360.0f, 100.0f / 170 }, { 360.0f, 100.0f / 170 }, { 360.0f, 100.0f / 170 } } },
    { 0x0120, 8, 60.0f, 210.0f,  // Dragunov <- RE9's automatic sniper rifle
      { { 0.0f, 0.0f }, { 45.0f, 10.0f / 170 }, { 52.0f, 30.0f / 170 }, { 60.0f, 85.0f / 170 }, { 360.0f, 100.0f / 170 },
        { 360.0f, 100.0f / 170 }, { 360.0f, 100.0f / 170 }, { 360.0f, 100.0f / 170 }, { 360.0f, 100.0f / 170 }, { 360.0f, 100.0f / 170 } } },
};
std::atomic<int> g_sigReload{ 0 };  // 0 the WCX's, 1 the SYG-12's, 2 RE9's Clatter carbine's
constexpr float kHandgunGun[10][2] = { { 0.0f, 0.0f },           { 68.0f, 20.0f / 102 },  { 108.0f, 55.0f / 102 }, { 125.0f, 60.0f / 102 },
                                       { 312.0f, 101.0f / 102 }, { 312.0f, 101.0f / 102 }, { 312.0f, 101.0f / 102 }, { 312.0f, 101.0f / 102 },
                                       { 312.0f, 101.0f / 102 }, { 312.0f, 101.0f / 102 } };
// The Lightning Hawk too (user, 2026-11-19: "a magnum, but mechanically a handgun"): its own reload (wp1a motion 4) is the M92F's 102 frames,
// its magazine the same joint 4 at the same place (research/re9/handgun_mags.py; no top round joint 5).
constexpr uint16_t kTacticalHandguns[] = { 0x0102, 0x0110, 0x0111, 0x0112, 0x011E, 0x011F, 0x0129, 0x011A };
constexpr float kHandgunFill = 108.0f;

const TacticalWeapon* TacticalOf(uint16_t item) {
    for (const TacticalWeapon& w : kTacticalWeapons)
        if (w.item == item) return &w;
    for (const TacticalWeapon& w : kRe8Tactical)
        if (w.item == item && (item != 0x0109 || w.slot == 5 + std::clamp(g_sigReload.load(std::memory_order_relaxed), 0, 2))) return &w;
    static TacticalWeapon handgun = [] {
        TacticalWeapon w{ 0, 1, kHandgunFill, 250.0f, {} };
        for (int k = 0; k < 10; ++k) w.gun[k][0] = kHandgunGun[k][0], w.gun[k][1] = kHandgunGun[k][1];
        return w;
    }();
    for (uint16_t h : kTacticalHandguns)
        if (h == item) return &handgun;
    return nullptr;
}

float GunFrameOf(const TacticalWeapon& w, float f) {
    constexpr int n = static_cast<int>(std::size(w.gun));
    for (int k = 1; k < n; ++k)
        if (f <= w.gun[k][0]) {
            const float span = std::max(1e-3f, w.gun[k][0] - w.gun[k - 1][0]);
            const float t = std::clamp((f - w.gun[k - 1][0]) / span, 0.0f, 1.0f);
            return w.gun[k - 1][1] + t * (w.gun[k][1] - w.gun[k - 1][1]);
        }
    return w.gun[n - 1][1];
}

struct TacticalRun {
    uintptr_t player = 0, record = 0, gun = 0;
    const TacticalWeapon* weapon = nullptr;
    uint32_t motion = 0;      // ours, (bank << 8) | slot
    ULONGLONG since = 0, endedAt = 0;
    bool active = false, filled = false;
    uint32_t gunMotion = 0;   // the gun's reload motion on its layer 0 (noted at its start)
    uintptr_t param = 0;      // the weapon's parameters (VA 0x11B5170 + (item & 0xFF) * 0x140): +0x24 cancel, +0x28 end, as they were
    float paramCancel = 0.0f, paramEnd = 0.0f;
    float gunSpeed = -1.0f;   // its speed before we held it
};
std::mutex g_tacLock;
TacticalRun g_tac;

// The handgun's magazine in Chris's left hand (user, 2026-11-17: "the handgun's magazine does not follow Chris's hand at all, I think it
// follows the native animation"): the gun's own magazine (its joint id 4, the top round id 5 its child: every handgun of ours,
// research/re9/handgun_mags.py) went the M92F's own way (dropped out, another one put in) while Leon's hand swapped them under the well.
// Now, after the game built the joints (camera.cpp's view copy cave, game thread, TacticalMagazineFrame): left in the gun until our frame
// kMagFrom (its place in the right hand's frame - joint 8, the gun's - noted there), then gripped by the left hand (wrist joint 13) where
// it is at that moment - the hand under the well - and carried by it rigidly, put back into the well over the kMagRamp frames before
// kMagIn; its round with it. (First tried: held where it is at rest when the left hand is where our motion's FK puts it at 108 - user:
// "it is not in the hand, I see it moving beside it"; the live hand against that FK logged once per reload: kLeftAtIn.) A left-handed
// player keeps the gun's own way. Published by TickTactical (render thread) for the game thread.
constexpr float kMagFrom = 68.0f, kMagRamp = 6.0f, kMagIn = 108.0f;
constexpr float kLeftAtIn[16] = { -0.86134f, -0.50348f, -0.06790f, 0.0f, 0.21401f, -0.23838f, -0.94730f, 0.0f,
                                  0.46076f,  -0.83047f, 0.31307f,  0.0f, -1.29999f, 3.75928f, -2.62271f, 1.0f };
std::atomic<uintptr_t> g_magPlayer{ 0 }, g_magGun{ 0 };
std::atomic<uint32_t> g_magMotion{ 0 }, g_magRun{ 0 };
bool g_magCave = false;  // render thread: the camera's view copy cave held for it (camera.cpp applies it only while it has users)
// The second magazine (user, 2026-11-17: "in RE9's original animation there are two magazines in the tactical reload: one he takes at the
// belt, swaps with the one in the gun, then stows the gun's one; here only one is there, Chris's hand empty in the first part"): a hidden
// copy of the gun in hand (inventory.cpp MakeItemCopy, put exactly where the gun is by player.cpp) of which only the magazine is drawn
// (every other joint shrunk to nothing: a weapon's vertices follow one joint). The copy's magazine is the NEW one: in the left hand from
// the belt (kNewTake) as Leon's hand holds it when it pushes it in (kLeftAtIn), into the well over the kMagRamp frames before kMagIn,
// there until kStow. The gun's own magazine is the OLD one: gripped where it is at kMagFrom, carried to the pouch, back in the gun at
// kStow, where the copy's disappears (the same place: nothing jumps). Without the copy (the dual pistols' copy there, or AddItem failed):
// the single magazine taken out and put back as before.
constexpr float kNewTake = 18.0f, kStow = 188.0f;
// Hand-overs with the gun (smoothstep): the old magazine leaves the well into the hand over kOldOut, the new one goes from the hand
// into the well over kNewIn.
constexpr float kOldOutFrom = 44.0f, kOldOutTo = 64.0f, kNewInFrom = 100.0f, kNewInTo = 108.0f;
std::atomic<uintptr_t> g_magCopy{ 0 };  // its unit (read by the game thread)
int g_magCopyRecord = -1;               // render thread
uintptr_t g_magCopyPlayer = 0;

// Both magazines in Chris's left hand as Leon holds them (user, 2026-11-17, pictures: "completely wrongly turned, not naturally in the
// hand", then with RE9's gun-relative paths "both a few cm beside Chris's hand": his left hand sits ~10 cm away from Leon's on the gun):
// RE9's gun motion of the same reload (wp0100_Handgun00H_1200_Reload: #8 the old magazine, #9 the new one, both children of Leon's R_Wep)
// holds them rigidly in Leon's left hand (the new one 0-102, the old one 66-188); research/re9/mag_grip.py put those grips into Chris's
// joint 13 (his hand's axes are Leon's: 0.0 degrees over the motion; the gun's turn G solved with it; the magazine joints 1.7 cm apart):
// DataDir\motions\re9_handgun_grips.txt, per frame and magazine the turn to apply to the RE5 magazine's rest turn in the gun (row-vector
// 3x3: rest rows x it) and its place in joint 13's frame (cm).
constexpr int kMagTrackMax = 400;
float g_magTrack[2][kMagTrackMax][12];
std::atomic<int> g_magTrackFrames{ 0 };

void LoadMagTracks() {  // render thread, before the frame code may read them
    if (g_magTrackFrames.load() > 0) return;
    FILE* f = nullptr;
    if (_wfopen_s(&f, (logx::DataDir() + L"\\motions\\re9_handgun_grips.txt").c_str(), L"r") != 0 || !f) {
        LOG("tactical reload: motions\\re9_handgun_grips.txt not found: the magazines held as before");
        return;
    }
    char line[512];
    int frames = 0;
    while (fgets(line, sizeof(line), f)) {
        int fr = -1, which = -1;
        float v[12];
        if (line[0] != '#' &&
            sscanf_s(line, "%d %d %f %f %f %f %f %f %f %f %f %f %f %f", &fr, &which, &v[0], &v[1], &v[2], &v[3], &v[4], &v[5], &v[6], &v[7],
                     &v[8], &v[9], &v[10], &v[11]) == 14 &&
            fr >= 0 && fr < kMagTrackMax && (which == 0 || which == 1)) {
            std::memcpy(g_magTrack[which][fr], v, sizeof(v));
            frames = std::max(frames, fr + 1);
        }
    }
    fclose(f);
    g_magTrackFrames = frames;
    LOG("tactical reload: RE9's magazine grips read (%d frames)", frames);
}

void DropMagazineCopy() {
    g_magCopy = 0;
    SetMagazineCopyUnit(0);
    if (g_magCopyRecord >= 0) RemoveItemCopy(g_magCopyPlayer, g_magCopyRecord);
    g_magCopyRecord = -1;
    g_magCopyPlayer = 0;
}

// The game's fill of player p's tactical reload is refused (also an interrupted one's commit, a moment after its end): ours is made at its
// magazine-in frame.
bool TacticalRefusesFill(uintptr_t p) {
    std::lock_guard<std::mutex> lock(g_tacLock);
    return g_tac.player == p && g_tac.weapon && (g_tac.active || GetTickCount64() - g_tac.endedAt < 500);
}

using StepFn = void(__fastcall*)(void* action, void* edx);
StepFn g_step = nullptr;

// The game's fill of a reload we lead is refused (also the commit of an interrupted one).
void __fastcall HookStep(void* action, void* edx) {
    const uintptr_t a = reinterpret_cast<uintptr_t>(action);
    uint8_t state = 0;
    uintptr_t p = 0;
    if (!g_ownFill && g_shellOn.load(std::memory_order_relaxed) && mem::Read(a + 0x14, state) && state == 1 &&
        mem::Read(a + 0x18, p) && p)
        for (const ShellRun& r : g_runs)
            if (r.player == p && r.weapon && a == ReloadActionOf(p)) return;
    // A tactical reload's fill is ours, at its magazine-in frame.
    if (!g_ownFill && mem::Read(a + 0x14, state) && state == 1 && mem::Read(a + 0x18, p) && p && a == ReloadActionOf(p) &&
        TacticalRefusesFill(p))
        return;
    // "Balle dans la chambre (+1)": the game's fill of a weapon holding a round fills one more.
    bool chamber = false;
    if (!g_ownFill && mem::Read(a + 0x14, state) && state == 1 && mem::Read(a + 0x18, p) && p && a == ReloadActionOf(p)) {
        uint16_t item = 0;
        uintptr_t unit = 0;
        if (const uintptr_t record = HeldRecord(p, &item, &unit)) chamber = ChamberFillBegin(record);
    }
    g_step(action, edx);
    if (chamber) ChamberFillEnd();
}

bool EnsureStepHook() {
    if (g_step) return true;
    uint8_t* const target = mem::Rva(0x8728C0);
    static constexpr uint8_t kExpected[] = { 0x57, 0x8B, 0xF9, 0x8B, 0x4F, 0x18, 0x85, 0xC9 };
    if (!mem::IsGameCode(target, sizeof(kExpected)) || std::memcmp(target, kExpected, sizeof(kExpected)) != 0) {
        LOG("shell reload: unexpected bytes at the reload step %s", mem::Hex(target, sizeof(kExpected)).c_str());
        return false;
    }
    void* original = nullptr;
    const MH_STATUS created = MH_CreateHook(target, reinterpret_cast<void*>(&HookStep), &original);
    if ((created != MH_OK && created != MH_ERROR_ALREADY_CREATED) || MH_EnableHook(target) != MH_OK) {
        LOG("shell reload: reload step hook %s", MH_StatusToString(created));
        return false;
    }
    g_step = reinterpret_cast<StepFn>(original);
    LOG("shell reload: reload step hook installed at %p", target);
    return true;
}

// One push: the game's step in its fill state, the capacity read as the count + the shells per push.
bool PushShell(ShellRun& r) {
    const uintptr_t action = ReloadActionOf(r.player);
    uint8_t state = 0;
    if (!g_step || !action || !mem::Read(action + 0x14, state)) return false;
    const int before = Count(r.record);
    SetMagazineCap(r.record, before + std::clamp(ShellsPerPush(r.weapon->item), 1, 20));
    g_ownFill = true;
    mem::Write<uint8_t>(action + 0x14, 1);
    __try {
        g_step(reinterpret_cast<void*>(action), nullptr);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    mem::Write<uint8_t>(action + 0x14, state);
    g_ownFill = false;
    SetMagazineCap(0, 0);
    const int after = Count(r.record);
    ++r.pushed;
    LOG("shell reload: push %d (%d -> %d of %d)", r.pushed, before, after, Capacity(r.player, r.record));
    return after > before;
}

// The game's own fill of player p's reload, now (its clamp, reserve and infinite rules; its chambered round).
bool GameReloadFill(uintptr_t p) {
    const uintptr_t action = ReloadActionOf(p);
    uint8_t state = 0;
    uint16_t item = 0;
    uintptr_t unit = 0;
    const uintptr_t record = HeldRecord(p, &item, &unit);
    if (!g_step || !action || !record || !mem::Read(action + 0x14, state)) return false;
    const bool chamber = ChamberFillBegin(record);
    g_ownFill = true;
    mem::Write<uint8_t>(action + 0x14, 1);
    __try {
        g_step(reinterpret_cast<void*>(action), nullptr);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    mem::Write<uint8_t>(action + 0x14, state);
    g_ownFill = false;
    if (chamber) ChamberFillEnd();
    return true;
}

float LayerLength(uintptr_t unit, int n) {
    float f = 0.0f;
    mem::Read(Layer(unit, n) + 0x1C, f);
    return f;
}

void TickTactical() {
    const uintptr_t p = actors::InGame() ? actors::Player(0) : 0;
    const ULONGLONG now = GetTickCount64();
    // Our motions put in his lists while a weapon of ours is in hand with the option on (the SetMotion hook asks them quietly).
    static ULONGLONG nextPreload = 0;
    if (p && now >= nextPreload && ChamberOptionOn()) {
        nextPreload = now + 1000;
        uint16_t item = 0;
        uintptr_t gun = 0;
        if (HeldRecord(p, &item, &gun))
            if (const TacticalWeapon* w = TacticalOf(item)) TacticalReloadMotion(w->slot, true);
    }
    std::lock_guard<std::mutex> lock(g_tacLock);
    TacticalRun& r = g_tac;
    if (!r.active) {
        if (g_magCave) {
            g_magGun = 0;
            UseCameraCopyCave(false);
            g_magCave = false;
        }
        if (g_magCopyRecord >= 0 || g_magCopy.load(std::memory_order_relaxed)) DropMagazineCopy();
        return;
    }
    uint32_t action = 0;
    const bool ours = p == r.player && LayerMotion(p, 0) == (r.motion & 0xFFFF);
    if (p != r.player || !mem::Read(p + 0x10E0, action) || action != kReloadAction || (!ours && now - r.since > 300)) {
        if (r.gun && r.gunMotion && r.gunSpeed >= 0.0f && LayerMotion(r.gun, 0) == r.gunMotion) mem::Write(Layer(r.gun, 0) + 0x24, r.gunSpeed);
        LOG("tactical reload: over (action %X, %s, %d round(s) now)", action, r.filled ? "filled" : "not filled", r.record ? Count(r.record) : -1);
        g_magGun = 0;
        if (r.param) {
            mem::Write(r.param + 0x24, r.paramCancel);
            mem::Write(r.param + 0x28, r.paramEnd);
            r.param = 0;
        }
        r.active = false;
        r.endedAt = now;
        return;
    }
    if (!ours) return;
    const float frame = LayerFrame(p, 0);
    if (!r.filled && frame >= r.weapon->fill) {
        r.filled = true;
        const int before = Count(r.record);
        const bool done = GameReloadFill(p);
        LOG("tactical reload: the magazine in at frame %.1f (%d -> %d)%s", frame, before, Count(r.record), done ? "" : ", the fill failed");
    }
    if (!r.gun) return;
    // A handgun (the shared entry, item 0): its magazine carried by the left hand (TacticalMagazineFrame).
    if (r.weapon->item == 0 && g_magGun.load(std::memory_order_relaxed) != r.gun && (g_magCave || (g_magCave = UseCameraCopyCave(true)))) {
        // The second magazine's copy, made before the frame code may use it (not with the dual pistols' left gun there).
        LoadMagTracks();
        if (g_magCopyRecord >= 0 || g_magCopy.load(std::memory_order_relaxed)) DropMagazineCopy();
        uint16_t item = 0;
        uintptr_t held = 0, unit = 0;
        if (!DualUnit() && HeldRecord(r.player, &item, &held)) {
            g_magCopyRecord = MakeItemCopy(r.player, item, &unit);
            g_magCopyPlayer = r.player;
            if (g_magCopyRecord >= 0 && unit && SetMagazineCopyUnit(unit))
                g_magCopy = unit;
            else
                DropMagazineCopy();
        }
        LOG("tactical reload: second magazine %s", g_magCopy.load() ? "made (a copy of the gun, its magazine only)" : "not made: one magazine");
        g_magPlayer = r.player;
        g_magMotion = r.motion & 0xFFFF;
        g_magRun.fetch_add(1);
        g_magGun = r.gun;
        LOG("tactical reload: the magazine to the left hand from frame %.0f to %.0f (gun %08X)", kMagFrom, kMagIn, static_cast<unsigned>(r.gun));
    }
    if (!r.gunMotion && LayerFrame(r.gun, 0) < 15.0f && LayerLength(r.gun, 0) >= 60.0f) {
        r.gunMotion = LayerMotion(r.gun, 0);
        LOG("tactical reload: the gun's own motion %X (%.0f frames) held to ours", r.gunMotion, LayerLength(r.gun, 0));
    }
    if (!r.gunMotion || LayerMotion(r.gun, 0) != r.gunMotion) return;
    if (r.gunSpeed < 0.0f) mem::Read(Layer(r.gun, 0) + 0x24, r.gunSpeed);
    mem::Write(Layer(r.gun, 0) + 0x24, 0.0f);
    mem::Write(Layer(r.gun, 0) + 0x18, GunFrameOf(*r.weapon, frame) * std::max(1.0f, LayerLength(r.gun, 0) - 1.0f));
}

void StartAt(uintptr_t unit, int layer, uint32_t motion, float frame, float blend = kBlend) {
    using SetMotionFn = uint32_t(__fastcall*)(void* self, void* edx, uint32_t layer, uint32_t motion, float blend, float start,
                                              float speed, uint32_t mode);
    uintptr_t vtable = 0, fn = 0;
    float speed = 1.0f;
    uint16_t mode = 0;
    if (!mem::Read(unit, vtable) || !vtable || !mem::Read(vtable + 0x1E4, fn) || !fn) return;
    mem::Read(Layer(unit, layer) + 0x24, speed);
    mem::Read(Layer(unit, layer) + 0xA, mode);
    __try {
        reinterpret_cast<SetMotionFn>(fn)(reinterpret_cast<void*>(unit), nullptr, layer, motion, blend, frame, speed, mode);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

// Every reload layer and the gun to the frame matching `target` on the told layer (they run at fixed paces).
void JumpTo(const ShellRun& r, float target) {
    const float from = LayerFrame(r.player, r.weapon->layer);
    if (from <= 0.0f) return;
    const float scale = target / from;
    for (int n = 0; n < kReloadLayers; ++n)
        if (r.motions[n] && LayerMotion(r.player, n) == r.motions[n])
            StartAt(r.player, n, r.motions[n], LayerFrame(r.player, n) * scale);
    if (r.gun && r.gunMotion && LayerMotion(r.gun, 0) == r.gunMotion) mem::Write(Layer(r.gun, 0) + 0x18, LayerFrame(r.gun, 0) * scale);
}

void RequestAction(uintptr_t p, uint32_t action) {
    using RequestFn = void(__fastcall*)(void* self, void* edx, int action, int a, int b, int c, int d);
    uintptr_t vtable = 0, fn = 0;
    if (!mem::Read(p, vtable) || !mem::Read(vtable + 0xDC, fn) || !fn) return;
    __try {
        reinterpret_cast<RequestFn>(fn)(reinterpret_cast<void*>(p), nullptr, static_cast<int>(action), 0, 0, -1, 0);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

void AllowCancel(uintptr_t p) {
    using FlagFn = void(__fastcall*)(void* self, void* edx, uint32_t flag, float delay);
    __try {
        reinterpret_cast<FlagFn>(mem::Rva(0x75C350))(reinterpret_cast<void*>(p), nullptr, kCancelFlag, 0.0f);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

void TickShellPlayer(int i) {
    ShellRun& r = g_runs[i];
    const uintptr_t p = actors::InGame() ? actors::Player(i) : 0;
    uint32_t action = 0;
    if (!g_shellOn.load(std::memory_order_relaxed) || !p || !mem::Read(p + 0x10E0, action) || action != kReloadAction) {
        if (r.weapon) LOG("shell reload: player %d's reload over (%d shell(s), %d now)", i + 1, r.pushed, Count(r.record));
        r = ShellRun{};
        return;
    }
    if (r.player != p) {
        r = ShellRun{};
        r.player = p;
        uint16_t item = 0;
        r.record = HeldRecord(p, &item, &r.gun);
        r.weapon = r.record ? ShellWeaponOf(item) : nullptr;
        if (!r.weapon) return;
        for (int n = 0; n < kReloadLayers; ++n)
            if (LayerFrame(p, n) < 15.0f) r.motions[n] = LayerMotion(p, n);  // started with the reload
        if (r.gun && LayerFrame(r.gun, 0) < 15.0f) r.gunMotion = LayerMotion(r.gun, 0);
        r.last = LayerFrame(p, r.weapon->layer);
        r.aimHeld = i == 0 && Player1AimHeld(false);
        LOG("shell reload: player %d reloads %04X (%d of %d), motion %X", i + 1, item, Count(r.record),
            Capacity(p, r.record), r.motions[r.weapon->layer]);
    }
    if (r.weapon && i == 0 && !r.cancelled) {  // a new press of the aim stops it
        const bool aim = Player1AimHeld(false);  // the pad's aim too (its held mask)
        if (aim && !r.aimHeld) {
            r.cancelled = true;
            AllowCancel(p);
            RequestAction(p, kAimBegin);
            uint32_t now = 0;
            mem::Read(p + 0x10E0, now);
            LOG("shell reload: aim pressed, reload stopped after %d push(es) (%d now, action %X)", r.pushed, Count(r.record), now);
        }
        r.aimHeld = aim;
    }
    if (r.cancelled) return;
    if (!r.weapon || !r.motions[r.weapon->layer] || LayerMotion(p, r.weapon->layer) != r.motions[r.weapon->layer]) return;
    const ShellWeapon& w = *r.weapon;
    const float last = r.last;
    float now = LayerFrame(p, w.layer);
    const auto crossed = [&](float mark) { return last < mark && now >= mark; };
    if (w.shellAt[3] > 0.0f) {  // four rounds natively (the revolvers)
        const int per = std::max(1, ShellsPerPush(w.item));
        const auto missing = [&] { return r.dry ? 0 : std::max(0, Capacity(r.player, r.record) - Count(r.record)); };
        const auto pushesLeft = [&] { return (missing() + per - 1) / per; };
        for (float at : w.shellAt)
            if (crossed(at) && missing() > 0 && !PushShell(r)) r.dry = true;
        bool jumped = false;
        if (r.pushed >= 1)
            for (int left = 0; left < 3 && !jumped; ++left)
                if (crossed(w.skipFrom[left]) && pushesLeft() == left) {
                    const float from = now;
                    now = w.skipTo[left] + (now - w.skipFrom[left]);
                    JumpTo(r, now);
                    jumped = true;
                    LOG("shell reload: %d more push(es), %d gesture(s) skipped (frame %.1f -> %.1f)", left, 3 - left, from, now);
                }
        if (!jumped && crossed(w.cycleTo) && pushesLeft() > 1) {
            now = w.cycleFrom + (now - w.cycleTo);
            JumpTo(r, now);
            LOG("shell reload: another push (%d missing), back to frame %.1f", missing(), now);
        }
        r.last = now;
        return;
    }
    if (w.lastShell > 0.0f) {  // the first push is the cycle, a second push gives the last round (the S75)
        const int per = std::max(1, ShellsPerPush(w.item));
        const auto missing = [&] { return r.dry ? 0 : std::max(0, Capacity(r.player, r.record) - Count(r.record)); };
        if (r.pushed == 0 && crossed(w.cycleFrom) && missing() <= per) {  // one push is enough: the second one
            const float from = now;
            now = w.cycleTo + (now - w.cycleFrom);
            JumpTo(r, now);
            LOG("shell reload: one push missing, the first skipped (frame %.1f -> %.1f)", from, now);
        } else {
            if (crossed(w.cycleShell) && !PushShell(r)) r.dry = true;
            const int left = missing();
            if (crossed(w.cycleTo) && left > per) {
                now = w.cycleFrom + (now - w.cycleTo);
                JumpTo(r, now);
                LOG("shell reload: another push (%d missing), back to frame %.1f", left, now);
            } else if (crossed(w.lastShell) && !PushShell(r)) {
                r.dry = true;
            }
        }
        r.last = now;
        return;
    }
    if (r.pushed == 0 && crossed(w.firstShell) && !PushShell(r)) r.dry = true;
    if (crossed(w.cycleFrom) && !Missing(r)) {  // full after the first: the second shell's cycle skipped
        now = w.cycleTo + (now - w.cycleFrom);
        JumpTo(r, now);
    } else {
        if (crossed(w.cycleShell) && !PushShell(r)) r.dry = true;
        if (crossed(w.cycleTo) && Missing(r)) {  // another shell's cycle
            now = w.cycleFrom + (now - w.cycleTo);
            JumpTo(r, now);
        }
    }
    r.last = now;
}

// Research (2026-11-04, the weapons' reloads and shots): with DataDir\reload_shots present, player 1's reloads (0x1F)
// and shots (0x1E) pictured every 3 frames of layer 1 at half size (shot_rl<n>_<frame x 10>.bmp; it costs frames).
struct ShotRun {
    uintptr_t player = 0;
    uint32_t action = 0;
    bool on = false;
    int index = 0;
    float next = 0.0f;
};
ShotRun g_shotRun;
int g_shotRuns = 0;

// Also the dodges (0x4E..0x56), every melee move (0x30..0x4D, 0x6F, 0xAC, 0xAD, the trainer's 0x81), the crossings
// (0x28..0x2E, 0x71..0x76, 0x7B..0x7F) and the events (0x80000000): the first person's turns and its ghost
// (2026-11-04), their frames on layer 0.
bool PicturedMove(uint32_t a) {
    return (a >= 0x4E && a <= 0x56) || (a >= 0x30 && a <= 0x4D) || a == 0x6F || a == 0xAC || a == 0xAD || a == 0x81 ||
           (a >= 0x28 && a <= 0x2E) || (a >= 0x71 && a <= 0x76) || (a >= 0x7B && a <= 0x7F) || a == 0x80000000u;
}

void TickResearchShots() {
    const uintptr_t p = actors::InGame() ? actors::Player(0) : 0;
    uint32_t action = 0;
    if (!p || !mem::Read(p + 0x10E0, action) || (action != kReloadAction && action != 0x1E && !PicturedMove(action))) {
        g_shotRun = ShotRun{};
        return;
    }
    if (g_shotRun.player != p || g_shotRun.action != action) {
        g_shotRun = ShotRun{};
        g_shotRun.player = p;
        g_shotRun.action = action;
        g_shotRun.on = GetFileAttributesW((logx::DataDir() + L"\\reload_shots").c_str()) != INVALID_FILE_ATTRIBUTES;
        if (g_shotRun.on) g_shotRun.index = ++g_shotRuns;
    }
    if (!g_shotRun.on) return;
    const float frame = LayerFrame(p, PicturedMove(action) ? 0 : 1);
    if (frame >= g_shotRun.next || frame < g_shotRun.next - 6.0f) {
        char label[32];
        sprintf_s(label, "rl%d_%04d", g_shotRun.index, static_cast<int>(frame * 10.0f));
        hooks::RequestShot(label, 2);
        g_shotRun.next = frame + 3.0f;
    }
}

// The Hydra fired with the Ithaca M37's motions (quick_knife.cpp, RE6 mode) pumps a fore-end it has not (user,
// 2026-11-04: "keep the barrel going up and down, cut the hand that pumps between them, for the Hydra only"; then "the
// grenade launcher and the Jail Breaker too", which take the Ithaca's motions with the iron sights). Recorded
// (research/shell_reload/hydra_fire.txt, action 0x1E, layers 0-5 and the gun's own motion 2 at one pace, layer 1 =
// 0x51E): the recoil 0-10, the barrel down to a lowered hold 10-38, the pump 39-57 (the only frames where the hands
// are not 44.5 cm apart), back up to the aim 57-88. 37.5 -> 57.1 cuts the pump (right hand 2.6 cm, left 9 cm apart,
// blended over 8 frames). The men's Ithaca list only (recorded on Chris; a woman's is not).
bool PumpLessItem(uint16_t item) {
    return item == 0x0119 || item == 0x0117 || item == 0x010C || (item >= 0x0125 && item <= 0x0127) ||
           (item >= 0x0139 && item <= 0x013B);
}
constexpr uint32_t kFireAction = 0x1E;
constexpr float kPumpFrom = 37.5f, kPumpTo = 57.1f, kPumpBlend = 8.0f;
struct FireCut {
    uintptr_t player = 0;
    float last = 0.0f;
    bool done = false;
};
FireCut g_fireCut;

void TickHydraFire() {
    const uintptr_t p = actors::InGame() ? actors::Player(0) : 0;
    uint32_t action = 0;
    uint16_t item = 0;
    uintptr_t gun = 0;
    if (!p || !mem::Read(p + 0x10E0, action) || action != kFireAction || !HeldRecord(p, &item, &gun) ||
        !PumpLessItem(item) || !WeaponBankIsIthaca(p)) {
        g_fireCut = FireCut{};
        return;
    }
    const float now = LayerFrame(p, 1);
    if (g_fireCut.player != p || now < g_fireCut.last - 1.0f) {  // a new shot
        g_fireCut = FireCut{};
        g_fireCut.player = p;
    }
    if (!g_fireCut.done && g_fireCut.last < kPumpFrom && now >= kPumpFrom && now < kPumpTo) {
        const float target = kPumpTo + (now - kPumpFrom);
        for (int n = 0; n < kReloadLayers; ++n) {  // the fire's layers run in step with layer 1
            const float frame = LayerFrame(p, n);
            if (std::fabs(frame - now) < 1.0f) StartAt(p, n, LayerMotion(p, n), target + (frame - now), kPumpBlend);
        }
        if (gun && std::fabs(LayerFrame(gun, 0) - now) < 1.0f) mem::Write(Layer(gun, 0) + 0x18, target + (LayerFrame(gun, 0) - now));
        g_fireCut.done = true;
        LOG("shot with the Ithaca's motions: its pump cut for %04X (frame %.1f -> %.1f)", item, now, target);
        g_fireCut.last = target;
        return;
    }
    g_fireCut.last = now;
}

// The Px4 (item 0x011F, uWp1f: never given by the game - the Ultimate Trainer gives it) (user, 2026-11-19: "at every shot its slide goes down
// into the barrel, the same in the reload"): its motion list pawn\wp\wp1f\motion\wp1f holds its own motions 0, 1 and 22-25 (its slide joint 2
// at z 10.63, its magazine joint 4 at its own place) and, in 2-5 and 40, the M92F's copied (its slide at z 7.31, 3.3 cm lower; its magazine
// and the M92F's round joint 5): the game plays 2-5 for the shot, the last shot and the reloads. Its offsets 2-5 pointed at its own 22-25, 40
// at 0 (the list's data in memory, shared by every Px4); given back at the unload.
constexpr uintptr_t kMotionListVtableRva = 0xCB6114;  // rMotionList
constexpr uint8_t kPx4Slots[5] = { 2, 3, 4, 5, 40 }, kPx4Own[5] = { 22, 23, 24, 25, 0 };
struct Px4Patch {
    uintptr_t data;
    uint32_t original[5];
};
std::vector<Px4Patch> g_px4Patches;  // render thread
void TickPx4Motions() {
    static DWORD last = 0;
    const DWORD now = GetTickCount();
    if (now - last < 500 || !actors::InGame()) return;
    last = now;
    for (int i = 0; i < 2; ++i) {
        const uintptr_t pl = actors::Player(i);
        uintptr_t gun = 0, object = 0, vtable = 0, data = 0;
        char path[48]{};
        if (!pl || !mem::Read(pl + 0x2634, gun) || !gun || !mem::Read(gun + 0xA88, object) || !object || !mem::Read(object, vtable) ||
            vtable != reinterpret_cast<uintptr_t>(mem::Rva(kMotionListVtableRva)) ||
            !mem::SafeRead(reinterpret_cast<void*>(object + 4), path, sizeof(path) - 1) || _stricmp(path, "pawn\\wp\\wp1f\\motion\\wp1f") != 0 ||
            !mem::Read(object + 0x60, data) || !data)
            continue;
        uint8_t header[8]{};
        uint16_t count = 0;
        if (!mem::SafeRead(reinterpret_cast<void*>(data), header, sizeof(header)) || std::memcmp(header, "LMT\0", 4) != 0 || header[4] != 51 ||
            !mem::Read(data + 6, count) || count <= 40)
            continue;
        uint32_t own[5]{}, now5[5]{};
        bool readable = true;
        for (int k = 0; k < 5; ++k)
            readable = readable && mem::Read(data + 8 + 4 * kPx4Own[k], own[k]) && own[k] && mem::Read(data + 8 + 4 * kPx4Slots[k], now5[k]);
        if (!readable || std::memcmp(own, now5, sizeof(own)) == 0) continue;  // done already
        Px4Patch patch{ data, {} };
        std::memcpy(patch.original, now5, sizeof(now5));
        bool known = false;
        for (const Px4Patch& p : g_px4Patches) known = known || p.data == data;
        if (!known) g_px4Patches.push_back(patch);
        for (int k = 0; k < 5; ++k) mem::Write<uint32_t>(data + 8 + 4 * kPx4Slots[k], own[k]);
        LOG("Px4: its motions 2-5 and 40 (the M92F's, the slide 3.3 cm low) now its own 22-25 and 0 (list %08X, player %d)",
            static_cast<unsigned>(data), i + 1);
    }
}
void RestorePx4Motions() {
    for (const Px4Patch& p : g_px4Patches) {
        uint8_t header[4]{};
        if (!mem::SafeRead(reinterpret_cast<void*>(p.data), header, sizeof(header)) || std::memcmp(header, "LMT\0", 4) != 0) continue;
        for (int k = 0; k < 5; ++k) mem::Write<uint32_t>(p.data + 8 + 4 * kPx4Slots[k], p.original[k]);
    }
    g_px4Patches.clear();
}

void TickShellReload() {
    for (int i = 0; i < 2; ++i) TickShellPlayer(i);
    TickTactical();
    TickPx4Motions();
    TickHydraFire();
    TickResearchShots();
}
}  // namespace

// swaps.cpp's SetMotion hook (game thread): player 1's reload on layers 0-2 with rounds left (tactical) becomes another game's, decided on
// layer 0 (the game asks 0, 1, 2 in turn at the reload's start); speed 1 on the three.
uint32_t TacticalReloadLayer(uintptr_t unit, uint32_t layer, uint32_t motion, uint32_t& speed) {
    if (layer > 2 || (motion >> 8) != 5 || !unit || unit != actors::Player(0) || !ChamberOptionOn() || OwnSetMotionCall()) return motion;
    const uint32_t slot = motion & 0xFF;
    uint32_t action = 0;
    if ((slot != 0x20 && slot != 0x21 && slot != 0x1F) || !mem::Read(unit + 0x10E0, action) || action != kReloadAction || Re6GroundState() != 0)
        return motion;
    const ULONGLONG now = GetTickCount64();
    std::lock_guard<std::mutex> lock(g_tacLock);
    if (layer == 0) {  // a new reload
        g_tac = TacticalRun{};
        g_magGun = 0;
        uint16_t item = 0;
        uintptr_t gun = 0;
        const uintptr_t record = HeldRecord(unit, &item, &gun);
        const TacticalWeapon* w = record ? TacticalOf(item) : nullptr;
        if (!w) return motion;
        const int count = Count(record);
        if (count < 1) {
            LOG("tactical reload: %04X empty, the game's reload", item);
            return motion;
        }
        const uint32_t ours = TacticalReloadMotion(w->slot, true);
        if (!ours) {
            LOG("tactical reload: %04X with %d round(s) left, its motion not in player 1's lists yet: the game's reload", item, count);
            return motion;
        }
        // The reload's own frames for its motion (user, 2026-11-17: "the handgun's reload loops oddly and the gun does not even reload" -
        // logged: over after 0.79 s, not filled; the M92F's parameters are fill 62, cancel 70, end 102 for RE5's 102-frame motion, so a
        // move cut ours at 70, before its magazine at 160, and the game asked it again): the cancel after our magazine, the end at our
        // motion's, given back when it is over (TickTactical).
        g_tac.param = reinterpret_cast<uintptr_t>(mem::Rva(0xDB5170)) + (item & 0xFFu) * 0x140u;
        if (!mem::Read(g_tac.param + 0x24, g_tac.paramCancel) || !mem::Read(g_tac.param + 0x28, g_tac.paramEnd)) g_tac.param = 0;
        g_tac.player = unit;
        g_tac.record = record;
        g_tac.gun = gun;
        g_tac.weapon = w;
        g_tac.motion = ours;
        g_tac.since = now;
        g_tac.active = true;
        if (g_tac.param) {
            mem::Write(g_tac.param + 0x24, w->cancel);
            mem::Write(g_tac.param + 0x28, 9999.0f);  // its motion's own end (the action also ends with layer 0's motion)
        }
        LOG("tactical reload: %04X with %d round(s) left: motion %X in place of %X", item, count, ours, motion);
    } else if (!g_tac.active || g_tac.player != unit || now - g_tac.since > 500) {
        return motion;
    }
    const float one = 1.0f;
    std::memcpy(&speed, &one, sizeof(speed));
    return g_tac.motion;
}

bool ShellReloadWeapon(uint16_t item) { return ShellWeaponOf(item) != nullptr; }
bool EnsureReloadStepHook() { return EnsureStepHook(); }

void RegisterShellReload() {
    Add({ .id = "ammo.shell_reload", .name = "Rechargement cartouche par cartouche",
          .help = "Les fusils à pompe et les revolvers se rechargent une cartouche à la fois, comme dans RE4 et RE6 : "
                  "Chris met autant de cartouches qu'il en manque (une seule s'il n'en manque qu'une, vingt s'il en "
                  "manque vingt) avant de pomper, et chaque cartouche mise compte tout de suite : interrompu, le "
                  "rechargement garde celles déjà mises. Les cartouches mises à chaque geste se règlent par arme dans le "
                  "tableau ci-dessous (« Cartouches par geste », jamais plus qu'il n'en manque). Viser arrête le "
                  "rechargement. Pour l'instant : l'Ithaca M37, le M3, l'Hydra, le Jail Breaker, le fusil S75 et les revolvers "
                  "S&W M29 et M500.",
          .category = "Munitions", .kind = Kind::Toggle,
          .set = [](bool on) {
              if (on && (!EnsureMagazineCapHook() || !EnsureStepHook())) return false;
              g_shellOn = on;
              return true;
          },
          .available = [] { return game::IsSupported(); } });
    Add({ .id = "ammo.tactical_sig", .name = "Test : rechargement tactique du SIG 556",
          .help = "Réglage de test, retiré une fois le choix fait. Avec « Balle dans la chambre (+1) » : le rechargement de Resident Evil 8 (troisième personne) que joue Chris avec le SIG "
                  "556 quand il reste des balles : celui du WCX ou du SYG-12 (RE8), ou celui de la carabine Clatter (RE9). Le VZ61 prend celui "
                  "du V61, l'AK-74 celui du Dragoon, le PSG1 et le Dragunov celui du fusil de précision automatique de RE9.",
          .category = "Munitions", .kind = Kind::Choice, .available = [] { return game::IsSupported(); },
          .choose = [](int index) {
              if (index < 0 || index > 2) return false;
              g_sigReload.store(index, std::memory_order_relaxed);
              return true;
          },
          .value = 0, .valueMin = 0, .valueMax = 2, .valueFormat = "%.0f",
          .choices = { "WCX (RE8)", "SYG-12 (RE8)", "Carabine Clatter (RE9)" } });
    OnFrame(TickShellReload);
    OnRestore(RestorePx4Motions);  // the Px4's own list as the game loaded it
    OnRestore([] {
        g_shellOn = false;
        SetMagazineCap(0, 0);
        for (ShellRun& r : g_runs) r = ShellRun{};
        g_fireCut = FireCut{};
        std::lock_guard<std::mutex> lock(g_tacLock);
        if (g_tac.active && g_tac.gun && g_tac.gunMotion && g_tac.gunSpeed >= 0.0f && LayerMotion(g_tac.gun, 0) == g_tac.gunMotion)
            mem::Write(Layer(g_tac.gun, 0) + 0x24, g_tac.gunSpeed);
        if (g_tac.param) {
            mem::Write(g_tac.param + 0x24, g_tac.paramCancel);
            mem::Write(g_tac.param + 0x28, g_tac.paramEnd);
        }
        g_tac = TacticalRun{};
        g_magGun = 0;
        if (g_magCave) {
            UseCameraCopyCave(false);
            g_magCave = false;
        }
        DropMagazineCopy();
    });
}
// camera.cpp's view copy cave (game thread, after the joints are built; several times a frame - the same result each time): see g_magGun.
namespace {
uintptr_t JointRecordById(uintptr_t unit, uint8_t id) {
    uintptr_t joints = 0;
    uint32_t count = 0;
    if (!mem::Read(unit + 0x318, joints) || !joints || !mem::Read(unit + 0x314, count) || count > 255) return 0;
    for (uint32_t i = 0; i < count; ++i) {
        uint8_t jid = 0xFF;
        if (mem::Read(joints + i * 0x90 + 7, jid) && jid == id) return joints + i * 0x90;
    }
    return 0;
}

// Row-vector 4x4 (the translation in the last row), as the game's.
bool Inverse4(const float (&m)[16], float (&out)[16]) {
    const float a = m[0], b = m[1], c = m[2], d = m[4], e = m[5], f = m[6], g = m[8], h = m[9], i = m[10];
    const float det = a * (e * i - f * h) - b * (d * i - f * g) + c * (d * h - e * g);
    if (det > -1e-8f && det < 1e-8f) return false;
    const float k = 1.0f / det;
    const float r[9] = { (e * i - f * h) * k, (c * h - b * i) * k, (b * f - c * e) * k, (f * g - d * i) * k, (a * i - c * g) * k,
                         (c * d - a * f) * k, (d * h - e * g) * k, (b * g - a * h) * k, (a * e - b * d) * k };
    for (int row = 0; row < 3; ++row) {
        for (int col = 0; col < 3; ++col) out[row * 4 + col] = r[row * 3 + col];
        out[row * 4 + 3] = 0.0f;
    }
    for (int col = 0; col < 3; ++col) out[12 + col] = -(m[12] * r[col] + m[13] * r[3 + col] + m[14] * r[6 + col]);
    out[15] = 1.0f;
    return true;
}

void Multiply4(const float (&a)[16], const float (&b)[16], float (&out)[16]) {
    float t[16];
    for (int row = 0; row < 4; ++row)
        for (int col = 0; col < 4; ++col) {
            float sum = 0.0f;
            for (int k = 0; k < 4; ++k) sum += a[row * 4 + k] * b[k * 4 + col];
            t[row * 4 + col] = sum;
        }
    std::memcpy(out, t, sizeof(t));
}

// a -> b by w: the places lerped, the axes lerped then made square again (their lengths - the scale - lerped too).
void Blend4(const float (&a)[16], const float (&b)[16], float w, float (&out)[16]) {
    float axis[3][3], len[3];
    for (int row = 0; row < 3; ++row) {
        float la = 0.0f, lb = 0.0f;
        for (int col = 0; col < 3; ++col) {
            la += a[row * 4 + col] * a[row * 4 + col];
            lb += b[row * 4 + col] * b[row * 4 + col];
            axis[row][col] = a[row * 4 + col] + (b[row * 4 + col] - a[row * 4 + col]) * w;
        }
        len[row] = std::sqrt(la) + (std::sqrt(lb) - std::sqrt(la)) * w;
    }
    auto normalize = [](float (&v)[3]) {
        const float l = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
        if (l > 1e-6f)
            for (float& c : v) c /= l;
    };
    normalize(axis[0]);
    const float d = axis[1][0] * axis[0][0] + axis[1][1] * axis[0][1] + axis[1][2] * axis[0][2];
    for (int col = 0; col < 3; ++col) axis[1][col] -= d * axis[0][col];
    normalize(axis[1]);
    // z = x cross y, on the side the blended z points to
    float z[3] = { axis[0][1] * axis[1][2] - axis[0][2] * axis[1][1], axis[0][2] * axis[1][0] - axis[0][0] * axis[1][2],
                   axis[0][0] * axis[1][1] - axis[0][1] * axis[1][0] };
    if (z[0] * axis[2][0] + z[1] * axis[2][1] + z[2] * axis[2][2] < 0.0f)
        for (float& c : z) c = -c;
    for (int col = 0; col < 3; ++col) axis[2][col] = z[col];
    for (int row = 0; row < 3; ++row) {
        for (int col = 0; col < 3; ++col) out[row * 4 + col] = axis[row][col] * len[row];
        out[row * 4 + 3] = 0.0f;
    }
    for (int col = 0; col < 3; ++col) out[12 + col] = a[12 + col] + (b[12 + col] - a[12 + col]) * w;
    out[15] = 1.0f;
}
}  // namespace

// The magazine's rest noted before RE9's old magazine leaves the gun (its #8 still seated to 42).
constexpr float kMagCapture = 40.0f;

// Magazine `which` (0 old, 1 new) at `frame` in the left hand's frame (joint 13): its rest's axes (rows) turned by the grip, at its place.
bool MagInHand(int which, float frame, const float (&rest)[16], float (&out)[16]) {
    const int n = g_magTrackFrames.load(std::memory_order_relaxed);
    if (n < 2) return false;
    const float f = std::clamp(frame, 0.0f, static_cast<float>(n - 1));
    const int a = static_cast<int>(f), b = std::min(a + 1, n - 1);
    const auto make = [which](int fr, float (&m)[16]) {
        const float* v = g_magTrack[which][fr];
        const float t[16] = { v[0], v[1], v[2], 0.0f, v[3], v[4], v[5], 0.0f, v[6], v[7], v[8], 0.0f, v[9], v[10], v[11], 1.0f };
        std::memcpy(m, t, sizeof(t));
    };
    float da[16], db[16], d[16];
    make(a, da);
    make(b, db);
    Blend4(da, db, f - static_cast<float>(a), d);
    for (int row = 0; row < 3; ++row) {
        for (int col = 0; col < 3; ++col)
            out[row * 4 + col] = rest[row * 4] * d[col] + rest[row * 4 + 1] * d[4 + col] + rest[row * 4 + 2] * d[8 + col];
        out[row * 4 + 3] = 0.0f;
    }
    for (int col = 0; col < 3; ++col) out[12 + col] = d[12 + col];
    out[15] = 1.0f;
    return true;
}

// Research (2026-11-17, user: "no difference at all"): why the frame stops, once per change and reload.
void MagazineWhy(int why, uint32_t a, uint32_t b) {
    static uint32_t seenRun = ~0u;
    static int last = -1;
    if (seenRun != g_magRun.load(std::memory_order_relaxed)) {
        seenRun = g_magRun.load(std::memory_order_relaxed);
        last = -1;
    }
    if (why == last) return;
    last = why;
    static const char* const kWhy[] = { "carried", "not our motion on layer 0", "left-handed", "joints missing", "no rest yet" };
    LOG("tactical reload: magazine frame: %s (%X / %X)", kWhy[std::clamp(why, 0, 4)], a, b);
}

// The copy's joints shrunk to nothing (their axes zeroed: their vertices collapse on the joint's place), but the magazine's (4) and its
// round's (5) when `keepMagazine`. Idempotent (the frame code runs several times a frame).
void ShrinkCopy(uintptr_t copy, bool keepMagazine) {
    uintptr_t joints = 0;
    uint32_t count = 0;
    if (!mem::Read(copy + 0x318, joints) || !joints || !mem::Read(copy + 0x314, count) || count > 255) return;
    static const float zero[12] = {};
    for (uint32_t i = 0; i < count; ++i) {
        uint8_t id = 0xFF;
        if (!mem::Read(joints + i * 0x90 + 7, id) || (keepMagazine && (id == 4 || id == 5))) continue;
        mem::SafeWrite(reinterpret_cast<void*>(joints + i * 0x90 + 0x50), zero, sizeof(zero));
    }
}

void TacticalMagazineFrame() {
    const uintptr_t gun = g_magGun.load(std::memory_order_relaxed), p = g_magPlayer.load(std::memory_order_relaxed);
    const uintptr_t copy = g_magCopy.load(std::memory_order_relaxed);
    if (copy) {  // nothing of the copy drawn, but the new magazine while it is in play (below)
        __try {
            ShrinkCopy(copy, false);
        } __except (EXCEPTION_EXECUTE_HANDLER) {
        }
    }
    if (!gun || !p) return;
    __try {
        uint32_t motion = 0;
        float frame = 0.0f;
        uint8_t hand = 0;
        if (!mem::Read(p + 0x384, motion) || (motion & 0xFFFF) != g_magMotion.load(std::memory_order_relaxed) || !mem::Read(p + 0x398, frame)) {
            MagazineWhy(1, motion, g_magMotion.load(std::memory_order_relaxed));
            return;
        }
        if (!mem::Read(p + 0x1AF9, hand) || hand == 1) {
            MagazineWhy(2, hand, 0);
            return;
        }
        const uintptr_t right = JointRecordById(p, 8), left = JointRecordById(p, 13), mag = JointRecordById(gun, 4);
        const uintptr_t round = JointRecordById(gun, 5);
        float j8[16], j13[16], m4[16];
        if (!right || !left || !mag || !mem::SafeRead(reinterpret_cast<void*>(right + 0x50), j8, sizeof(j8)) ||
            !mem::SafeRead(reinterpret_cast<void*>(left + 0x50), j13, sizeof(j13)) ||
            !mem::SafeRead(reinterpret_cast<void*>(mag + 0x50), m4, sizeof(m4))) {
            MagazineWhy(3, (right ? 1u : 0u) | (left ? 2u : 0u) | (mag ? 4u : 0u), static_cast<uint32_t>(gun));
            return;
        }
        static uint32_t run = 0;
        static bool haveRest = false, haveRound = false, haveHold = false;
        static float rest[16];        // the magazine in the right hand's frame, in the gun
        static float roundInMag[16];  // its top round in the magazine's frame
        static float hold[16];        // the old magazine in the left hand's frame, from the grip on (without the copy)
        if (run != g_magRun.load(std::memory_order_relaxed)) {
            run = g_magRun.load(std::memory_order_relaxed);
            haveRest = haveRound = haveHold = false;
        }
        // (The live left hand matched our motion's FK within a millimetre, 2026-11-17: research/re9/mag_hand.py.)
        if (frame < kMagCapture) {  // in the gun: its place there and its round's in it, noted
            float inv8[16], inv4[16], r5[16];
            if (Inverse4(j8, inv8)) {
                Multiply4(m4, inv8, rest);
                haveRest = true;
            }
            if (round && mem::SafeRead(reinterpret_cast<void*>(round + 0x50), r5, sizeof(r5)) && Inverse4(m4, inv4)) {
                Multiply4(r5, inv4, roundInMag);
                haveRound = true;
            }
        }
        if (!haveRest) {
            MagazineWhy(4, static_cast<uint32_t>(frame), 0);
            return;
        }
        MagazineWhy(0, static_cast<uint32_t>(frame), copy ? 2u : 1u);
        float atRest[16];
        Multiply4(rest, j8, atRest);
        // Into the well over kMagRamp frames before kMagIn (smoothstep).
        float in = std::clamp((frame - (kMagIn - kMagRamp)) / kMagRamp, 0.0f, 1.0f);
        in = in * in * (3.0f - 2.0f * in);

        // RE9's grips (with the copy): each magazine in the left hand (joint 13), handed over with the gun's well (atRest).
        if (copy && g_magTrackFrames.load(std::memory_order_relaxed) >= 2) {
            const auto smooth = [](float x) {
                x = std::clamp(x, 0.0f, 1.0f);
                return x * x * (3.0f - 2.0f * x);
            };
            float inHand[16], world[16], out[16], r[16];
            if (frame >= kNewTake && frame < kStow && MagInHand(1, frame, rest, inHand)) {
                const uintptr_t c4 = JointRecordById(copy, 4), c5 = JointRecordById(copy, 5);
                Multiply4(inHand, j13, world);
                Blend4(world, atRest, smooth((frame - kNewInFrom) / (kNewInTo - kNewInFrom)), out);
                if (c4) mem::SafeWrite(reinterpret_cast<void*>(c4 + 0x50), out, sizeof(out));
                if (c5 && haveRound) {
                    Multiply4(roundInMag, out, r);
                    mem::SafeWrite(reinterpret_cast<void*>(c5 + 0x50), r, sizeof(r));
                }
            }
            const float out0 = smooth((frame - kOldOutFrom) / (kOldOutTo - kOldOutFrom));
            if (frame < kStow && (out0 > 0.0f || frame >= kMagFrom) && MagInHand(0, frame, rest, inHand)) {
                Multiply4(inHand, j13, world);
                Blend4(atRest, world, out0, out);
                if (round && haveRound) {
                    Multiply4(roundInMag, out, r);
                    mem::SafeWrite(reinterpret_cast<void*>(round + 0x50), r, sizeof(r));
                }
                mem::SafeWrite(reinterpret_cast<void*>(mag + 0x50), out, sizeof(out));
            }
            return;
        }
        // The new magazine (the copy's): in the left hand from the belt as Leon's hand holds it when it pushes it in, then into the well.
        if (copy && frame >= kNewTake && frame < kStow) {
            const uintptr_t c4 = JointRecordById(copy, 4), c5 = JointRecordById(copy, 5);
            float invL[16], inHand[16], held[16], out[16];
            if (c4 && Inverse4(kLeftAtIn, invL)) {
                Multiply4(rest, invL, inHand);
                Multiply4(inHand, j13, held);
                Blend4(held, atRest, in, out);
                mem::SafeWrite(reinterpret_cast<void*>(c4 + 0x50), out, sizeof(out));
                float r[16];
                if (c5 && haveRound) {
                    Multiply4(roundInMag, out, r);
                    mem::SafeWrite(reinterpret_cast<void*>(c5 + 0x50), r, sizeof(r));
                }
            }
        }

        // The old magazine (the gun's own): gripped where it is at kMagFrom, carried by the left hand - to the pouch with the copy (back in
        // the gun at kStow, where the new one was), else put back into the well at kMagIn (one magazine).
        if (frame < kMagFrom || frame >= (copy ? kStow : kMagIn)) return;
        if (!haveHold) {
            float inv13[16];
            if (!Inverse4(j13, inv13)) return;
            Multiply4(atRest, inv13, hold);
            haveHold = true;
        }
        float held[16], out[16];
        Multiply4(hold, j13, held);
        if (copy)
            std::memcpy(out, held, sizeof(out));
        else
            Blend4(held, atRest, in, out);
        float r5[16];
        if (round && haveRound) {
            Multiply4(roundInMag, out, r5);
            mem::SafeWrite(reinterpret_cast<void*>(round + 0x50), r5, sizeof(r5));
        }
        mem::SafeWrite(reinterpret_cast<void*>(mag + 0x50), out, sizeof(out));
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}
}  // namespace features
