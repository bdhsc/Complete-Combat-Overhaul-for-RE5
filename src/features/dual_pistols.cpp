// RE6's dual pistols in RE5 (user, 2026-11-12: "the last big piece: firing with two pistols as in RE6 - a 'Double arme' box per
// handgun in the weapon table allowing to duplicate it with the inventory key while aiming; the transition to two guns, the pose
// with two guns, aiming, firing and quick shots with two guns"; 2026-11-13: "swap the reload for the dual weapons too",
// "duplicate Chris's weapon model for the left hand", "there is a two-pistol aim on the ground"; ammunition: one shared
// magazine, doubled).
// - The left gun: the game's own copy of the item in hand (inventory.cpp DualCopyMake: AddItem at grid "none", its own unit),
//   drawn in player 1's left hand by player.cpp's coordinate hook (the held gun's local matrix mirrored, "Arme en gaucher"'s
//   offset); hidden while another item is in hand.
// - The motions: re6_dual.lmt (tools/import_re6_motions.py duals, RE6's TgA / TgB of Leon's Wing Shooters) on the aim's three
//   layers (0 middle, 1 / 2 the pitch's sides: the game blends them), as the ground's poses: the game's requests there are
//   replaced in the SetMotion hook (swaps.cpp), and a tick puts them back where the game left its own.
// - The toggle: the inventory key (game button 0x16) pressed while aiming (0x1C) with an allowed weapon, hidden from the game
//   meanwhile (quick_knife.cpp's button queries).
#include "common/actors.hpp"
#include "common/features.hpp"
#include "common/game.hpp"
#include "common/i18n.hpp"
#include "common/log.hpp"
#include "common/mem.hpp"

#include <windows.h>

#include <MinHook.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <vector>

namespace features {
uint16_t PlayerHeldItem(uintptr_t player);        // knife.cpp
bool DualWeaponAllowed(uint16_t item);            // fire_rate.cpp: the weapon table's "Double arme"
bool AnyDualWeaponAllowed();                      // fire_rate.cpp
bool EnsureMagazineCapHook();                     // fire_rate.cpp
bool DualCopyMake();                              // inventory.cpp: the left hand's copy of the item in hand
bool DualCopyRemove();                            // inventory.cpp
void DualCopyForget();                            // inventory.cpp: a copy left with an old player (never removed from the new one)
void SetDualShown(bool shown);                    // player.cpp
uint32_t DualMotion(uint16_t index, bool quiet);  // re6_motions.cpp: a motion of re6_dual.lmt in player 1's lists
void Re6AimLayers(uintptr_t p, const uint32_t (&motions)[3], float startFrame, bool sync, float blend);  // movement.cpp
bool OwnSetMotionCall();                          // movement.cpp: the trainer's own SetMotion under way (this thread)
int Re6GroundState();                             // wesker_moves.cpp: 0 up, 1 lying, 2 ducked, 3 sliding
bool EnsureSetMotionHook();                       // swaps.cpp
bool EnsurePadQueryHooks();                       // quick_knife.cpp
bool RawButtonHeld(int button, int pad);          // quick_knife.cpp: as the player really holds it
int Player1Pad();                                 // movement.cpp
uintptr_t DualUnit();                             // player.cpp: the left hand's copy's unit
int ChamberRoundsAllowed(uintptr_t record);       // fire_rate.cpp: "Balle dans la chambre"'s extra rounds now

namespace {
constexpr int kInventoryButton = 0x16;  // the game's inventory button (the user's Tab; read live, 2026-11-13)
constexpr uint16_t kCount = 45;         // re6_dual.lmt's motions
// re6_dual.lmt's slots (tools/import_re6_motions.py duals).
constexpr uint16_t kAim = 0, kAimStart = 3, kRightShot = 6, kLeftShot = 9, kAimEnd = 12, kReload = 15, kQuickFront = 16,
                   kQuickTurn = 17, kQuickDual1 = 18, kQuickDual2 = 19, kGroundAim = 20, kGroundRight = 23, kGroundLeft = 26,
                   kSlidePose = 29, kSlideAim = 30, kIdle = 33, kMove = 34, kSplit = 35, kJoin = 38, kWalk = 41, kRunLegs = 42;

std::atomic<bool> g_on{ false };          // dual pistols on (render thread writes)
std::atomic<uint16_t> g_item{ 0 };        // the item duplicated
std::atomic<bool> g_inHand{ false };      // that item in player 1's hand now
std::atomic<uint32_t> g_ids[kCount]{};    // the motions' ids in player 1's lists (the hook reads them on the game thread)
std::atomic<int> g_side{ 1 };             // the last shot's gun: 0 right, 1 left (the first shot is the right one's)
std::atomic<ULONGLONG> g_lastShotAsk{ 0 };
std::atomic<bool> g_hideInventory{ false };  // the inventory button hidden from the game
std::atomic<uintptr_t> g_heldRecord{ 0 };    // the record of the duplicated gun in hand (its magazine doubled)
uintptr_t g_player = 0;                    // player 1 the copy was made for
bool g_copyMade = false;
uint32_t g_gameAim[3] = {};                // the game's aim on the three layers when the guns were split (put back at the end)
ULONGLONG g_removeAt = 0;                  // the copy removed then (the hands back together first)
ULONGLONG g_pendingToggle = 0;             // a press during the aim's raise, done in the aim
bool g_keyWas = false;
bool g_wasInHand = false;  // the duplicated gun in hand last tick, with two guns (the second's rounds taken out when it goes)
// Each gun's rounds while the two are out (user, 2026-11-13: "I fired the first down to 45, went to two and fired about ten, back to one
// I still had 45 - each gun keeps its own, a reload shares the capacity equally between the two"): the shared magazine is their sum; a
// shot takes a round from the gun that fired (the fire setup's side; the other when it is empty), a reload (the magazine growing) gives
// each half. Render thread; the shots begun per gun come from the game thread.
int g_right = 0, g_left = 0, g_lastShared = -1;
std::atomic<int> g_shotsBy[2]{};
int g_consumed[2] = {};
// The transitions (user, 2026-11-13: "no transitions from the single weapon to the double one"): 1 one gun to two (RE6's TgA 71), 2 two
// back to one (the same backwards); the copy goes at the join's end.
std::atomic<int> g_transition{ 0 };
ULONGLONG g_transitionSince = 0;

// The guns' twirl in the dual reload (re6_dual_spin.txt, tools/import_re6_motions.py: the Wing Shooter's own root, a key per frame).
struct SpinKey {
    float q[4], t[3];
};
std::vector<SpinKey> g_spin;  // loaded once (render thread), read by player.cpp's hook afterwards
std::atomic<bool> g_spinReady{ false };

void LoadSpin() {
    if (g_spinReady.load()) return;
    FILE* file = nullptr;
    const std::wstring path = logx::DataDir() + L"\\motions\\re6_dual_spin.txt";
    if (_wfopen_s(&file, path.c_str(), L"r") || !file) {
        LOG("dual pistols: no re6_dual_spin.txt (tools/import_re6_motions.py): no twirl in the reload");
        return;
    }
    char line[256];
    std::vector<SpinKey> keys;
    while (std::fgets(line, sizeof(line), file)) {
        int frame = 0;
        SpinKey k{};
        if (line[0] == '#' ||
            sscanf_s(line, "%d %f %f %f %f %f %f %f", &frame, &k.q[0], &k.q[1], &k.q[2], &k.q[3], &k.t[0], &k.t[1], &k.t[2]) != 8)
            continue;
        keys.push_back(k);
    }
    std::fclose(file);
    if (keys.size() < 2) return;
    g_spin = std::move(keys);
    g_spinReady = true;
    LOG("dual pistols: the reload's twirl loaded (%u frames)", static_cast<unsigned>(g_spin.size()));
}

// Layer n's motion (u16), frame and length.
bool LayerState(uintptr_t p, uint32_t n, uint16_t& motion, float& frame, float& length) {
    const uintptr_t record = p + 0x380 + n * 0xE0;
    return mem::Read(record + 4, motion) && mem::Read(record + 0x18, frame) && mem::Read(record + 0x1C, length);
}

uint32_t Id(uint16_t slot) { return slot < kCount ? g_ids[slot].load(std::memory_order_relaxed) : 0; }

// ---- The left gun's laser and muzzle flash (user, 2026-11-13: "the laser going from one then the other as in RE6", "the flame one in two
// too"). Both are the gun in hand's: the right one's, mapped onto the copy through their world matrices (unit +0xA0, row vectors, the
// translation in the last row): a point p of the right gun's world is p * inverse(right) * copy - the same place on the other gun.
constexpr uintptr_t kWorld = 0xA0;

// Inverse of an affine 4x4 (rotation and scale in the 3x3, translation in the last row).
bool Inverse(const float (&m)[16], float (&out)[16]) {
    const float a = m[0], b = m[1], c = m[2], d = m[4], e = m[5], f = m[6], g = m[8], h = m[9], i = m[10];
    const float det = a * (e * i - f * h) - b * (d * i - f * g) + c * (d * h - e * g);
    if (det > -1e-8f && det < 1e-8f) return false;
    const float k = 1.0f / det;
    float r[9] = { (e * i - f * h) * k, (c * h - b * i) * k, (b * f - c * e) * k, (f * g - d * i) * k, (a * i - c * g) * k,
                   (c * d - a * f) * k, (d * h - e * g) * k, (b * g - a * h) * k, (a * e - b * d) * k };
    for (int row = 0; row < 3; ++row) {
        for (int col = 0; col < 3; ++col) out[row * 4 + col] = r[row * 3 + col];
        out[row * 4 + 3] = 0.0f;
    }
    for (int col = 0; col < 3; ++col) out[12 + col] = -(m[12] * r[col] + m[13] * r[3 + col] + m[14] * r[6 + col]);
    out[15] = 1.0f;
    return true;
}

void Multiply(const float (&a)[16], const float (&b)[16], float (&out)[16]) {
    for (int row = 0; row < 4; ++row)
        for (int col = 0; col < 4; ++col) {
            float sum = 0.0f;
            for (int k = 0; k < 4; ++k) sum += a[row * 4 + k] * b[k * 4 + col];
            out[row * 4 + col] = sum;
        }
}

void Point(const float* p, const float (&m)[16], float* out) {
    const float x = p[0], y = p[1], z = p[2];
    for (int col = 0; col < 3; ++col) out[col] = x * m[col] + y * m[4 + col] + z * m[8 + col] + m[12 + col];
}

// right -> copy, from the units' world matrices; false when either is missing.
bool RightToLeft(float (&map)[16]) {
    const uintptr_t p = actors::Player(0), copy = DualUnit();
    uintptr_t held = 0;
    float right[16], left[16], inverse[16];
    if (!p || !copy || !mem::Read(p + 0x2634, held) || !held || held == copy ||
        !mem::SafeRead(reinterpret_cast<void*>(held + kWorld), right, sizeof(right)) ||
        !mem::SafeRead(reinterpret_cast<void*>(copy + kWorld), left, sizeof(left)) || !Inverse(right, inverse))
        return false;
    Multiply(inverse, left, map);
    return true;
}

// The laser's placement, VA 0x85D570 (uLaserSight, thiscall(byte, start*, end*, int, byte, matrix*, byte), ret 0x1C: start -> +0x210,
// end -> +0x220, the gun's matrix -> +0x310), called each frame by player 1's update (VA 0xB771A1). The gun that fires next has it:
// the left one after a shot of the right one.
using LaserSetFn = void(__fastcall*)(void* laser, void* edx, uint32_t a1, const float* start, const float* end, uint32_t a4, uint32_t a5,
                                     const float* matrix, uint32_t a7);
LaserSetFn g_laserSet = nullptr;

void __fastcall HookLaserSet(void* laser, void* edx, uint32_t a1, const float* start, const float* end, uint32_t a4, uint32_t a5,
                             const float* matrix, uint32_t a7) {
    const uintptr_t p = g_inHand.load(std::memory_order_relaxed) && g_side.load(std::memory_order_relaxed) == 0 ? actors::Player(0) : 0;
    uintptr_t own = 0;
    float map[16];
    if (p && start && matrix && mem::Read(p + 0x26DC, own) && own == reinterpret_cast<uintptr_t>(laser) && RightToLeft(map)) {
        float from[4] = {}, gun[16], moved[16];
        Point(start, map, from);
        std::memcpy(gun, matrix, sizeof(gun));
        Multiply(gun, map, moved);
        g_laserSet(laser, edx, a1, from, end, a4, a5, moved, a7);
        return;
    }
    g_laserSet(laser, edx, a1, start, end, a4, a5, matrix, a7);
}

// The guns' own shot effects (the flash: user, 2026-11-13 "the flame on the duplicated weapon is still missing"). Not spawned through
// any of the effect manager's calls that were hooked (logged): a shot makes uBioEffects (vtable VA 0xF6C268) of the gun's list
// effect\efl\wp\wp02\wp0200 with the gun as their parent (+0x18; joint +0x1C -1) - they follow it and die some time later (sampled
// live in the unit heap, scratchpad flash_sampler.py: five of them after a few shots, one a minute later). So for a left shot: the
// right gun's effects listed before its fire setup, those it has after (and for 300 ms) that were not there get the copy as their
// parent; any still on the copy goes back to the right gun before the copy is removed (never a parent destroyed).
constexpr uintptr_t kBioEffectVtable = 0xB6C268;  // RVA
constexpr int kMaxEffects = 64;
std::atomic<ULONGLONG> g_snapshotAt{ 0 };  // the last shot with two guns (the tick looks for its new effects for 300 ms)
std::atomic<bool> g_snapshotLeft{ false };
std::mutex g_effectsLock;                        // the game thread's fire setup and the render thread's tick

// The uBioEffects of the units' allocation (the one holding player 1) whose parent is `parent`.
int ScanEffects(uintptr_t p, uintptr_t parent, uintptr_t* out, int max) {
    MEMORY_BASIC_INFORMATION info{};
    if (!p || !parent || !VirtualQuery(reinterpret_cast<void*>(p), &info, sizeof(info))) return 0;
    const uintptr_t allocation = reinterpret_cast<uintptr_t>(info.AllocationBase);
    const uint32_t vtable = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(mem::Rva(kBioEffectVtable)));
    int found = 0;
    uintptr_t addr = allocation;
    static thread_local std::vector<uint8_t> chunk(0x10000);
    while (found < max && VirtualQuery(reinterpret_cast<void*>(addr), &info, sizeof(info)) &&
           reinterpret_cast<uintptr_t>(info.AllocationBase) == allocation) {
        const uintptr_t start = reinterpret_cast<uintptr_t>(info.BaseAddress), size = info.RegionSize;
        if (info.State == MEM_COMMIT && (info.Protect == PAGE_READWRITE || info.Protect == PAGE_READONLY))
            for (uintptr_t at = start; at < start + size && found < max; at += chunk.size() - 0x20) {
                const size_t n = static_cast<size_t>(std::min<uintptr_t>(chunk.size(), start + size - at));
                if (n < 0x20 || !mem::SafeRead(reinterpret_cast<void*>(at), chunk.data(), n)) continue;
                for (size_t i = 0; i + 0x1C <= n && found < max; i += 4) {
                    uint32_t v = 0, owner = 0;
                    std::memcpy(&v, chunk.data() + i, 4);
                    if (v != vtable) continue;
                    std::memcpy(&owner, chunk.data() + i + 0x18, 4);
                    if (owner != parent) continue;
                    const uintptr_t effect = at + i;
                    bool dup = false;
                    for (int k = 0; k < found; ++k) dup |= out[k] == effect;
                    if (!dup) out[found++] = effect;
                }
            }
        addr = start + size;
    }
    return found;
}

// The right gun's effects known so far (it reuses them shot after shot: user, 2026-11-13, after the new ones only were given to the copy,
// "the flame only on the left now, none on the right at all"). Their parent before each shot: the gun that fires.
std::atomic<uintptr_t> g_known[kMaxEffects]{};

bool OwnEffect(uintptr_t effect, uintptr_t gun, uintptr_t copy) {
    uintptr_t v = 0, parent = 0;
    return effect && mem::Read(effect, v) && v == reinterpret_cast<uintptr_t>(mem::Rva(kBioEffectVtable)) && mem::Read(effect + 0x18, parent) &&
           parent && (parent == gun || parent == copy);
}

int KnownCount() {
    int n = 0;
    for (auto& slot : g_known) n += slot.load(std::memory_order_relaxed) != 0;
    return n;
}

void Remember(uintptr_t effect) {
    for (auto& slot : g_known)
        if (slot.load(std::memory_order_relaxed) == effect) return;
    for (auto& slot : g_known) {
        uintptr_t expected = 0;
        if (slot.compare_exchange_strong(expected, effect)) return;
    }
}

// Every known effect still the gun's (or the copy's) given to `shooter`; the others forgotten (died, reused for something else).
void GiveKnownEffects(uintptr_t gun, uintptr_t copy, uintptr_t shooter) {
    for (auto& slot : g_known) {
        const uintptr_t effect = slot.load(std::memory_order_relaxed);
        if (!effect) continue;
        if (!OwnEffect(effect, gun, copy)) {
            slot.store(0, std::memory_order_relaxed);
            continue;
        }
        mem::Write<uintptr_t>(effect + 0x18, shooter);
    }
}

// The effects the right gun has now that are not known yet: remembered, and given to the copy for a left shot.
void TakeNewEffects(uintptr_t p, bool left) {
    const uintptr_t copy = DualUnit();
    uintptr_t gun = 0;
    if (!p || !copy || !mem::Read(p + 0x2634, gun) || !gun || gun == copy) return;
    uintptr_t now[kMaxEffects];
    const int count = ScanEffects(p, gun, now, kMaxEffects);
    int taken = 0;
    for (int k = 0; k < count; ++k) {
        bool known = false;
        for (auto& slot : g_known) known |= slot.load(std::memory_order_relaxed) == now[k];
        if (known) continue;
        Remember(now[k]);
        if (left) mem::Write<uintptr_t>(now[k] + 0x18, copy);
        ++taken;
    }
    static std::atomic<int> logged{ 0 };
    if (taken && logged.fetch_add(1) < 20)
        LOG("dual pistols: %d new shot effect(s) of the right gun (%s), %d known", taken, left ? "given to the left one" : "kept", KnownCount());
}

// Before the copy goes (or the gun leaves the hand): every known effect back to the right gun.
void ReleaseGunEffects() {
    std::lock_guard<std::mutex> lock(g_effectsLock);
    const uintptr_t p = actors::Player(0), copy = DualUnit();
    uintptr_t gun = 0;
    if (p && copy && mem::Read(p + 0x2634, gun) && gun) GiveKnownEffects(gun, copy, gun);
    for (auto& slot : g_known) slot.store(0, std::memory_order_relaxed);
    g_snapshotAt = 0;
}

// The fire action's setup (player action 0x1E, its vtable VA 0x1044510 +0x18 = VA 0xC8C8B0, thiscall, this +0x18 = the player): one call per
// shot, before its motions and its effects - the gun that fires is chosen here (the SetMotion requests came after the flash).
using FireSetupFn = void(__fastcall*)(void* action, void* edx);
FireSetupFn g_fireSetup = nullptr;
std::atomic<bool> g_fireSetupHooked{ false };

void NextShot(const char* how) {
    g_side = g_side.load() ^ 1;
    g_shotsBy[g_side.load() & 1].fetch_add(1);
    LOG("dual pistols: a shot of the %s gun (%s)", g_side.load() ? "left" : "right", how);
}

void __fastcall HookFireSetup(void* action, void* edx) {
    uintptr_t player = 0;
    if (g_inHand.load(std::memory_order_relaxed) && mem::Read(reinterpret_cast<uintptr_t>(action) + 0x18, player) && player &&
        player == actors::Player(0)) {
        NextShot(Re6GroundState() == 1 || Re6GroundState() == 3 ? "on the ground" : "standing");
        // The flash on the gun that fires: the gun's known effects given to it before the shot plays them; a left shot's new ones
        // (while few are known yet) found right after it and given to the copy.
        const bool left = g_side.load() == 1;
        std::lock_guard<std::mutex> lock(g_effectsLock);
        uintptr_t gun = 0;
        const uintptr_t copy = DualUnit();
        if (mem::Read(player + 0x2634, gun) && gun && copy) GiveKnownEffects(gun, copy, left ? copy : gun);
        g_fireSetup(action, edx);
        if (left && KnownCount() < 8) TakeNewEffects(player, true);
        g_snapshotLeft = left;
        g_snapshotAt = GetTickCount64();
        return;
    }
    g_fireSetup(action, edx);
}

bool HookOne(uintptr_t rva, const uint8_t* expected, size_t size, void* detour, void** original, const char* what) {
    uint8_t* target = mem::Rva(rva);
    if (!mem::IsGameCode(target, size) || std::memcmp(target, expected, size) != 0) {
        LOG("dual pistols: unexpected bytes for the %s %s", what, mem::Hex(target, size).c_str());
        return false;
    }
    mem::EnsureExecutable(target, size);
    MH_STATUS st = MH_CreateHook(target, detour, original);
    if (st != MH_OK) return false;  // another hook there (diag.effect_spawn_log): left alone
    st = MH_EnableHook(target);
    if (st != MH_OK && st != MH_ERROR_ENABLED) return false;
    LOG("dual pistols: %s hook installed at %p", what, target);
    return true;
}

void EnsureGunHooks() {
    static bool tried = false;
    if (tried) return;
    tried = true;
    const uint8_t laser[] = { 0x8A, 0x44, 0x24, 0x04, 0x88, 0x81, 0x04, 0x02, 0x00, 0x00 };
    const uint8_t fire[] = { 0x51, 0x56, 0x8B, 0xF1, 0xE8 };
    g_fireSetupHooked = HookOne(0x88C8B0, fire, sizeof(fire), reinterpret_cast<void*>(&HookFireSetup), reinterpret_cast<void**>(&g_fireSetup),
                                "fire setup");
    HookOne(0x45D570, laser, sizeof(laser), reinterpret_cast<void*>(&HookLaserSet), reinterpret_cast<void**>(&g_laserSet), "laser");
}

uint32_t Action(uintptr_t p) {
    uint32_t action = 0;
    return p && mem::Read(p + 0x10E0, action) ? action : 0xFFFFFFFFu;
}

bool Aiming(uint32_t action) { return action >= 0x1B && action <= 0x1E; }

// The record whose unit is in player 1's hand ([P+0x2634]).
uintptr_t HeldRecord(uintptr_t p) {
    uintptr_t held = 0;
    if (!p || !mem::Read(p + 0x2634, held) || !held) return 0;
    for (int k = 0; k < 24; ++k) {
        const uintptr_t record = p + 0x21A4 + 0x30u * k;
        uintptr_t unit = 0;
        if (mem::Read(record + 0x2C, unit) && unit == held) return record;
    }
    return 0;
}

void RefreshIds(bool quiet) {
    for (uint16_t i = 0; i < kCount; ++i) g_ids[i].store(DualMotion(i, quiet), std::memory_order_relaxed);
}

// The three layers wanted standing for this action (0: the game's).
bool StandingLayers(uint32_t action, uint32_t (&out)[3]) {
    uint16_t first = 0xFFFF;
    bool same = false;
    switch (action) {
    case 0x1B: first = kAimStart; break;
    case 0x1C: first = kAim; break;
    case 0x1D: first = kAimEnd; break;
    case 0x1E: first = g_side.load(std::memory_order_relaxed) ? kLeftShot : kRightShot; break;
    case 0x1F: first = kReload; same = true; break;
    default: return false;
    }
    for (uint16_t n = 0; n < 3; ++n) out[n] = Id(static_cast<uint16_t>(same ? first : first + n));
    // The aim's end: the game plays it on layer 0 alone, layers 1 / 2 emptied (logged 2026-11-13). Set there too they kept the weight 1
    // of a new layer instead of the pitch's share and the pitched copies won (user: "standing, letting go of the aim, a pose aiming up
    // with both guns for a second"): layer 0 only.
    if (action == 0x1D) {
        out[1] = out[2] = 0;
        return out[0] != 0;
    }
    return out[0] && out[1] && out[2];
}

void SaveGameAim(uintptr_t p) {
    for (uint32_t n = 0; n < 3; ++n) {
        uint16_t current = 0;
        mem::Read(p + 0x380 + n * 0xE0 + 4, current);
        g_gameAim[n] = current;
    }
}

// The second gun in its holster during a transition (re6_dual.lmt 35 / 38: RE6's draw TgA D7 for the left arm, 42 frames): not shown
// before the left hand reached the hip (the split's frame 6, after the blend from the grip) nor once it is back there (the join's last 6).
constexpr float kHolsterFrames = 6.0f;
bool TransitionLayers(int which, uint32_t (&out)[3]);  // below
bool CopyHolstered(uintptr_t p) {
    const int which = g_transition.load();
    uint32_t want[3]{};
    uint16_t motion = 0;
    float frame = 0.0f, length = 0.0f;
    if (!which || !TransitionLayers(which, want) || !LayerState(p, 0, motion, frame, length) || motion != (want[0] & 0xFFFF)) return false;
    return which == 1 ? frame < kHolsterFrames : frame > length - kHolsterFrames;
}

bool TransitionLayers(int which, uint32_t (&out)[3]) {
    const uint16_t first = which == 1 ? kSplit : kJoin;
    for (uint16_t n = 0; n < 3; ++n) out[n] = Id(static_cast<uint16_t>(first + n));
    return which && out[0] && out[1] && out[2];
}

void GrowMagazine(uintptr_t p, uintptr_t record);  // below

void TurnOn(uintptr_t p, uint16_t item) {
    if (!EnsureSetMotionHook() || !EnsureMagazineCapHook()) return;
    EnsureGunHooks();
    LoadSpin();
    DualMotion(0, false);  // the list loaded and put in player 1's lists (once), then every id
    RefreshIds(true);
    if (!Id(kAim)) {
        LOG("dual pistols: re6_dual.lmt not in player 1's lists");
        return;
    }
    if (g_copyMade) DualCopyRemove();
    g_copyMade = DualCopyMake();
    if (!g_copyMade) {
        Toast(i18n::Tr("Double arme : copie de l'arme impossible"), false);
        return;
    }
    g_player = p;
    g_item = item;
    g_side = 1;
    g_removeAt = 0;
    SaveGameAim(p);
    g_on = true;
    g_inHand = true;
    g_heldRecord = HeldRecord(p);  // its magazine doubled from now
    GrowMagazine(p, g_heldRecord.load());
    g_wasInHand = true;
    // The transition: from the game's two-handed aim (the left hand on the gun, where the copy appears) to RE6's two guns, TgA 71.
    uint32_t layers[3]{};
    const int ground = Re6GroundState();
    if ((ground == 0 || ground == 2) && TransitionLayers(1, layers)) {
        // Blended over 10 frames: the left hand goes from the gun's grip to the holster at the hip while RE6's draw starts.
        Re6AimLayers(p, layers, 0.0f, false, 10.0f);
        g_transition = 1;
        g_transitionSince = GetTickCount64();
    } else if ((ground == 0 || ground == 2) && StandingLayers(0x1C, layers)) {
        Re6AimLayers(p, layers, 0.0f, false, 8.0f);
    }
    LOG("dual pistols: on for %04X (the game's aim %X / %X / %X)", item, g_gameAim[0], g_gameAim[1], g_gameAim[2]);
}

// The second gun's rounds, per weapon (user, 2026-11-13: "going from two to one, the extended magazine stays at the extended count",
// then "save how many rounds are in the second pistol - always half of the other's when it is put away or the weapon changed - and
// leave them in it, always: one gun, I reload, the first goes to 50; two again, 50 plus what was left in the second"): the shared
// magazine split in two when the second gun goes away (holstered, or another weapon in hand), its half kept here and in DataDir\
// dual_rounds.ini, added back when it is drawn again. Render thread.
int g_holstered[0x40] = {};

std::wstring HolsteredPath() { return logx::DataDir() + L"\\dual_rounds.ini"; }

void SaveHolstered() {
    FILE* file = nullptr;
    if (_wfopen_s(&file, HolsteredPath().c_str(), L"w") || !file) return;
    for (int k = 0; k < 0x40; ++k)
        if (g_holstered[k] > 0) std::fprintf(file, "%04X=%d\n", 0x100 + k, g_holstered[k]);
    std::fclose(file);
}

void LoadHolstered() {
    FILE* file = nullptr;
    if (_wfopen_s(&file, HolsteredPath().c_str(), L"r") || !file) return;
    unsigned item = 0;
    int rounds = 0;
    while (fscanf_s(file, "%x=%d\n", &item, &rounds) == 2)
        if ((item >> 8) == 1 && (item & 0xFF) < 0x40 && rounds > 0 && rounds < 10000) g_holstered[item & 0x3F] = rounds;
    std::fclose(file);
}

int GameCapacity(uintptr_t p, uintptr_t record) {
    using CapacityFn = int(__fastcall*)(void* manager, void* edx, uintptr_t record);
    __try {
        return reinterpret_cast<CapacityFn>(mem::Rva(0x84C050))(reinterpret_cast<void*>(p + 0x21A0), nullptr, record);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

// The shared magazine's rounds followed per gun (every tick while the two are out).
void TrackRounds(uintptr_t record) {
    int32_t count = 0;
    if (!record || !mem::Read(record + 8, count)) return;
    if (g_lastShared < 0) {
        g_lastShared = count;
        return;
    }
    if (count < g_lastShared) {
        for (int n = g_lastShared - count; n > 0; --n) {
            const int pending[2] = { g_shotsBy[0].load() - g_consumed[0], g_shotsBy[1].load() - g_consumed[1] };
            int side = pending[0] > 0 && pending[0] >= pending[1] ? 0 : pending[1] > 0 ? 1 : (g_right >= g_left ? 0 : 1);
            if (pending[side] > 0) ++g_consumed[side];
            int& gun = side ? g_left : g_right;
            int& other = side ? g_right : g_left;
            if (gun > 0) --gun;
            else if (other > 0) --other;
        }
    } else if (count > g_lastShared) {  // a reload (or rounds added): the two share it equally
        g_left = count / 2;
        g_right = count - g_left;
    }
    if (g_right + g_left != count) {  // never apart from the shared magazine
        g_left = std::max(0, std::min(g_left, count));
        g_right = count - g_left;
    }
    for (int side = 0; side < 2; ++side)  // shots whose round never went (a refused fire): forgotten
        if (g_shotsBy[side].load() - g_consumed[side] > 3) g_consumed[side] = g_shotsBy[side].load() - 1;
    g_lastShared = count;
}

// The second gun goes (holstered, or another weapon in hand; g_heldRecord already cleared: one gun's capacity): each gun keeps its own
// rounds - the first's in the record, the second's kept - never more in the first than one gun's capacity (and its chambered round).
void ShrinkMagazine(uintptr_t p, uintptr_t record) {
    int32_t count = 0;
    uint32_t id = 0;
    if (!p || !record || !mem::Read(record + 8, count) || !mem::Read(record + 4, id)) return;
    TrackRounds(record);
    const int capacity = GameCapacity(p, record);
    g_lastShared = -1;
    if (capacity <= 0) return;
    const int allowed = capacity + std::min(ChamberRoundsAllowed(record), 1);
    int first = g_right, second = g_left;
    if (first + second != count) {
        second = std::max(0, std::min(second, count));
        first = count - second;
    }
    if (first > allowed) {
        second += first - allowed;
        first = allowed;
    }
    mem::Write<int32_t>(record + 8, first);
    g_holstered[id & 0x3F] += second;
    SaveHolstered();
    LOG("dual pistols: the second gun away, the magazine %d -> %d (the second gun %d)", count, first, g_holstered[id & 0x3F]);
}

// Two guns again: the first keeps its rounds, the second's are added (the shared magazine is their sum, up to its doubled capacity with
// the chambered rounds).
void GrowMagazine(uintptr_t p, uintptr_t record) {
    int32_t count = 0;
    uint32_t id = 0;
    for (int side = 0; side < 2; ++side) g_consumed[side] = g_shotsBy[side].load();
    if (!p || !record || !mem::Read(record + 8, count) || !mem::Read(record + 4, id)) return;
    g_right = std::max(0, static_cast<int>(count));
    g_left = 0;
    g_lastShared = count;
    const int capacity = GameCapacity(p, record);  // doubled now (g_heldRecord)
    if (capacity <= 0 || !g_holstered[id & 0x3F]) return;
    const int allowed = capacity + (ChamberRoundsAllowed(record) > 0 ? 2 : 0);
    const int back = std::min(g_holstered[id & 0x3F], std::max(0, allowed - static_cast<int>(count)));
    if (back <= 0) return;
    mem::Write<int32_t>(record + 8, count + back);
    g_holstered[id & 0x3F] -= back;
    g_left = back;
    g_lastShared = count + back;
    SaveHolstered();
    LOG("dual pistols: two guns again, the first %d + the second %d", static_cast<int>(count), back);
}

// One gun again: the game's aim back (its two-handed hold), the copy removed.
void FinishOff(uintptr_t p) {
    ReleaseGunEffects();
    const uintptr_t record = g_heldRecord.load();
    g_on = false;
    g_inHand = false;
    g_transition = 0;
    g_heldRecord = 0;
    if (g_wasInHand) ShrinkMagazine(p, record);
    g_wasInHand = false;
    const int ground = p ? Re6GroundState() : 0;
    // The left hand from the holster back to the gun's grip, blended (8 frames).
    if (p && Action(p) == 0x1C && g_gameAim[0] && (ground == 0 || ground == 2)) Re6AimLayers(p, g_gameAim, 0.0f, false, 8.0f);
    g_removeAt = 1;
    LOG("dual pistols: off (%04X)", g_item.load());
}

void TurnOff(uintptr_t p, bool atOnce) {
    if (!g_on.load()) return;
    // Two guns back to one (TgA 71 backwards), standing in the aim; the copy goes at its end (Tick).
    uint32_t layers[3]{};
    const int ground = p ? Re6GroundState() : 0;
    if (!atOnce && p && Action(p) == 0x1C && (ground == 0 || ground == 2) && TransitionLayers(2, layers)) {
        Re6AimLayers(p, layers, 0.0f, false, 4.0f);
        g_transition = 2;
        g_transitionSince = GetTickCount64();
        LOG("dual pistols: joining the guns");
        return;
    }
    FinishOff(p);
}

// Everything the first split needs, made ready in advance (user, 2026-11-13: "the first time the two guns come out there is a slight
// freeze; load it at the trainer's start"): with a weapon's "Double arme" ticked, once per player 1 - the hooks (MinHook stops every
// thread to put them), the reload's twirl, re6_dual.lmt read and put in his lists.
void Preload(uintptr_t p) {
    static uintptr_t doneFor = 0;
    static ULONGLONG lastCheck = 0;
    const ULONGLONG now = GetTickCount64();
    if (!p || p == doneFor || now - lastCheck < 1000) return;
    lastCheck = now;
    if (!AnyDualWeaponAllowed()) return;
    doneFor = p;
    EnsureSetMotionHook();
    EnsureMagazineCapHook();
    EnsurePadQueryHooks();
    EnsureGunHooks();
    LoadSpin();
    DualMotion(0, false);
    RefreshIds(true);
    LOG("dual pistols: made ready for player 1 %08X (%s)", static_cast<unsigned>(p), Id(kAim) ? "its motions in place" : "no motions");
}

void Tick() {
    const ULONGLONG now = GetTickCount64();
    const uintptr_t p = actors::InGame() ? actors::Player(0) : 0;
    Preload(p);
    // A new player 1 (a load, a restart): the copy went with the old one (and its record: nothing written there any more).
    if (g_copyMade && p != g_player) {
        for (auto& e : g_known) e.store(0, std::memory_order_relaxed);  // gone with the old player's units
        g_snapshotAt = 0;
        DualCopyForget();
        g_copyMade = false;
        g_wasInHand = false;
        g_heldRecord = 0;
        LOG("dual pistols: player 1 changed, the copy forgotten");
    }
    if (g_removeAt && now >= g_removeAt) {
        g_removeAt = 0;
        if (g_copyMade) DualCopyRemove();
        g_copyMade = false;
    }
    if (!p) {
        g_hideInventory = false;
        g_inHand = false;
        return;
    }
    const uint16_t held = PlayerHeldItem(p);
    const uint32_t action = Action(p);
    const bool allowed = held && DualWeaponAllowed(held);
    if (allowed) EnsurePadQueryHooks();
    // The toggle: the inventory key's press while aiming (a press during the raise waits for the aim).
    const bool key = RawButtonHeld(kInventoryButton, -1) || RawButtonHeld(kInventoryButton, Player1Pad());
    const bool on = g_on.load(std::memory_order_relaxed);
    const bool dualHeld = on && held == g_item.load(std::memory_order_relaxed);
    if (key && !g_keyWas && (allowed || dualHeld) && Aiming(action)) g_pendingToggle = now;
    g_keyWas = key;
    g_hideInventory = (allowed || dualHeld) && (Aiming(action) || (key && g_pendingToggle));
    if (g_pendingToggle && now - g_pendingToggle > 600) g_pendingToggle = 0;
    // A transition under way: over at its motion's end, or once the aim does something else (a shot, its end).
    if (const int which = g_transition.load()) {
        uint16_t motion = 0;
        float frame = 0.0f, length = 0.0f;
        uint32_t want[3]{};
        const bool playing = TransitionLayers(which, want) && LayerState(p, 0, motion, frame, length) && motion == (want[0] & 0xFFFF) &&
                             frame < length - 1.5f;
        if (action != 0x1C || now - g_transitionSince > 2000 || (!playing && now - g_transitionSince > 100)) {
            LOG("dual pistols: the %s over (frame %.0f of %.0f, action %X)", which == 1 ? "split" : "join", frame, length, action);
            if (which == 2) FinishOff(p);
            else g_transition = 0;
        }
    }
    if (g_pendingToggle && action == 0x1C && !g_removeAt && !g_transition.load()) {
        g_pendingToggle = 0;
        if (dualHeld) TurnOff(p, false);
        else if (allowed) TurnOn(p, held);
    }
    if (!g_on.load(std::memory_order_relaxed)) {
        g_inHand = false;
        return;
    }
    // The other gun (after a load, the copy made again for the new player 1, once the duplicated item is in hand).
    const bool inHand = held == g_item.load(std::memory_order_relaxed);
    if (inHand && !g_copyMade && !g_removeAt) {
        g_copyMade = DualCopyMake();
        g_player = p;
        LOG("dual pistols: the copy made again (%s)", g_copyMade ? "done" : "failed");
    }
    g_inHand = inHand && g_copyMade;
    SetDualShown(inHand && !CopyHolstered(p));
    // Another weapon in hand: the second gun keeps its half; back to the duplicated gun: its half back in the shared magazine.
    const bool both = inHand && g_copyMade;
    if (g_wasInHand && !both && p == g_player) {
        const uintptr_t record = g_heldRecord.load();
        g_heldRecord = 0;
        ShrinkMagazine(p, record);
        ReleaseGunEffects();
    }
    g_heldRecord = both ? HeldRecord(p) : 0;
    if (!g_wasInHand && both) GrowMagazine(p, g_heldRecord.load());
    // A shot's effects made after its fire setup: found three times within 300 ms (at 40, 120 and 250 ms), the left shot's to the copy.
    if (const ULONGLONG at = g_snapshotAt.load(); both && at) {
        static ULONGLONG lastAt = 0;
        static int done = 0;
        if (at != lastAt) {
            lastAt = at;
            done = 0;
        }
        static constexpr ULONGLONG kLooks[3] = { 40, 120, 250 };
        if (done < 3 && now - at >= kLooks[done]) {
            ++done;
            std::lock_guard<std::mutex> lock(g_effectsLock);
            TakeNewEffects(p, g_snapshotLeft.load());
        }
    }
    else if (both) TrackRounds(g_heldRecord.load());
    g_wasInHand = both;
    RefreshIds(true);
    if (!inHand) return;
    // Standing (or ducked): the layers the game left with its own motions get ours (a transition's while it plays).
    const int ground = Re6GroundState();
    uint32_t layers[3]{};
    if (const int which = g_transition.load(); which && action == 0x1C) {
        if (TransitionLayers(which, layers)) Re6AimLayers(p, layers, 0.0f, false, 4.0f);
    } else if ((ground == 0 || ground == 2) && StandingLayers(action, layers)) {
        Re6AimLayers(p, layers, 0.0f, false, 4.0f);
    }
}
}  // namespace

// new_weapons.cpp: the uBioEffects of the units' allocation whose parent is `parent` (the blood of the bloodless blades).
int FindUnitEffects(uintptr_t player, uintptr_t parent, uintptr_t* out, int max) { return ScanEffects(player, parent, out, max); }

// swaps.cpp's SetMotion hook (game thread): player 1's aim layers 0-2 with two guns. `asked` is the game's request before any
// other replacement (a fire motion of the game's own: a new shot, the other gun's turn); the trainer's own requests pass.
uint32_t DualLayerMotion(uintptr_t unit, uint32_t layer, uint32_t asked, uint32_t motion, uint32_t& start) {
    if (layer > 2 || !g_inHand.load(std::memory_order_relaxed) || unit != actors::Player(0) || OwnSetMotionCall()) return motion;
    const uint32_t action = Action(unit);
    const int ground = Re6GroundState();
    const bool lying = ground == 1 || ground == 3;
    const float zero = 0.0f;
    // The run (user, 2026-11-13: "running, the handgun run's legs put Chris side-on: use the spray run's legs"): the weapon list's run
    // 0x504 and its turning runs 0x505 / 0x506 become RE5's run with an item in hand (re6_dual.lmt 42-44, pl00wp06 04-06), at the
    // game's start frame; not when another replacement took it (the RE6 sprint).
    if (motion == asked && (asked >> 8) == 5 && (asked & 0xFF) >= 0x04 && (asked & 0xFF) <= 0x06) {
        const uint32_t ours = Id(static_cast<uint16_t>(kRunLegs + (asked & 0xFF) - 0x04));
        return ours ? ours : motion;
    }
    if (action == 0x1E) {
        const ULONGLONG now = GetTickCount64();
        // Without the fire setup's hook: the first request of a shot changes the gun.
        if (asked && now - g_lastShotAsk.exchange(now) > 50 && !g_fireSetupHooked.load(std::memory_order_relaxed))
            NextShot(lying ? "on the ground, from its motion" : "from its motion");
        const int side = g_side.load(std::memory_order_relaxed);
        const uint32_t ours = Id(static_cast<uint16_t>((lying ? (side ? kGroundLeft : kGroundRight) : (side ? kLeftShot : kRightShot)) + layer));
        if (!ours) return motion;
        std::memcpy(&start, &zero, sizeof(start));
        return ours;
    }
    if (action == 0x1F) {  // the dual reload, standing or down
        const uint32_t ours = Id(kReload);
        return ours ? ours : motion;
    }
    if (lying) return motion;  // the ground's own (wesker_moves.cpp Re6AimUpperBody with DualGroundLayers)
    // A transition: the game's aim asked again meanwhile keeps it where it is.
    if (const int which = g_transition.load(); which && action == 0x1C) {
        uint32_t want[3]{};
        uint16_t current = 0;
        float frame = 0.0f, length = 0.0f;
        if (TransitionLayers(which, want)) {
            if (!LayerState(unit, layer, current, frame, length) || current != (want[layer] & 0xFFFF)) frame = 0.0f;
            std::memcpy(&start, &frame, sizeof(start));
            return want[layer];
        }
    }
    uint16_t first = 0xFFFF;
    switch (action) {
    case 0x1B: first = kAimStart; break;
    case 0x1C: first = kAim; break;
    case 0x1D:
        if (layer != 0) return motion;  // the aim's end on layer 0 alone (StandingLayers)
        first = kAimEnd;
        break;
    default: return motion;
    }
    const uint32_t ours = Id(static_cast<uint16_t>(first + layer));
    if (!ours) return motion;
    if (action != 0x1C) std::memcpy(&start, &zero, sizeof(start));
    return ours;
}

// wesker_moves.cpp's RE6 ground (render thread): the three layers with two guns - the slide's pose, the slide's aim, the ground's
// aim, a shot of the current gun; `level` = one pose on the three layers (no pitch). False: not dual.
int DualGroundLayers(uintptr_t p, bool slidePose, bool slide, bool level, uint32_t (&layers)[3]) {
    if (!g_inHand.load(std::memory_order_relaxed) || p != actors::Player(0)) return 0;
    uint16_t first;
    const bool shot = Action(p) == 0x1E;
    if (shot) first = g_side.load(std::memory_order_relaxed) ? kGroundLeft : kGroundRight;
    else if (slidePose) first = kSlidePose, level = true;
    else if (slide) first = kSlideAim;
    else first = kGroundAim;
    uint32_t out[3];
    for (uint16_t n = 0; n < 3; ++n) out[n] = Id(static_cast<uint16_t>(level ? first : first + n));
    if (!out[0] || !out[1] || !out[2]) return 0;
    for (int n = 0; n < 3; ++n) layers[n] = out[n];
    return shot ? 2 : 1;
}

// quick_knife.cpp's RE6 quick shot with two guns (user, 2026-11-13: "the quick shot is still the plain one"): TgB D8 / DA are the
// one-gun shots' copies (their hands as BhB's); the two guns' are TgB E0 (both arms out, shot at frame 8, cancel 46) and EC (7 / 53),
// recorded chained: the first press E0, another within 2 s EC, then E0 again. The half-turn: the trainer turns him (the motion's
// own turn is dropped anyway).
uint32_t DualQuickShot(bool turn, float& fire, float& cancel) {
    (void)turn;
    if (!g_inHand.load(std::memory_order_relaxed)) return 0;
    static ULONGLONG last = 0;
    static bool second = false;
    const ULONGLONG now = GetTickCount64();
    second = last && now - last < 2000 ? !second : false;
    last = now;
    fire = second ? 7.0f : 8.0f;
    cancel = second ? 53.0f : 46.0f;
    return Id(second ? kQuickDual2 : kQuickDual1);
}

// player.cpp's attached-matrix hook: the twirl of a gun of the dual pistols (the right one in hand or the left copy) during the dual
// reload, at its layer 0 frame: the gun's own turn q and move t (its model's space), false otherwise.
bool DualGunSpin(uintptr_t unit, float (&q)[4], float (&t)[3]) {
    if (!unit || !g_inHand.load(std::memory_order_relaxed) || !g_spinReady.load(std::memory_order_acquire)) return false;
    const uintptr_t p = actors::Player(0);
    uintptr_t held = 0;
    if (!p || (unit != DualUnit() && (!mem::Read(p + 0x2634, held) || held != unit))) return false;
    uint16_t motion = 0;
    float frame = 0.0f, length = 0.0f;
    const uint32_t reload = Id(kReload);
    if (!reload || !LayerState(p, 0, motion, frame, length) || motion != (reload & 0xFFFF) || frame < 0.0f) return false;
    const size_t last = g_spin.size() - 1;
    const size_t a = std::min(static_cast<size_t>(frame), last), b = std::min(a + 1, last);
    const float w = std::min(1.0f, std::max(0.0f, frame - static_cast<float>(a)));
    const SpinKey &ka = g_spin[a], &kb = g_spin[b];
    float dot = 0.0f;
    for (int k = 0; k < 4; ++k) dot += ka.q[k] * kb.q[k];
    const float sign = dot < 0.0f ? -1.0f : 1.0f;
    float n = 0.0f;
    for (int k = 0; k < 4; ++k) {
        q[k] = ka.q[k] * (1.0f - w) + kb.q[k] * sign * w;
        n += q[k] * q[k];
    }
    n = std::sqrt(n);
    if (n < 1e-6f) return false;
    for (int k = 0; k < 4; ++k) q[k] /= n;
    for (int k = 0; k < 3; ++k) t[k] = ka.t[k] * (1.0f - w) + kb.t[k] * w;
    return true;
}

// movement.cpp's upper overlay: the pose with two guns out of the aim (0: not dual or not in hand).
uint32_t DualIdleMotion() { return g_inHand.load(std::memory_order_relaxed) ? Id(kIdle) : 0; }
// Moving: RE6's run (34) for RE5's run, its walk (41) for RE5's walk.
bool DualRunLegs(uint32_t motion) {
    if (!motion || !g_inHand.load(std::memory_order_relaxed)) return false;
    for (uint16_t k = 0; k < 3; ++k)
        if ((Id(static_cast<uint16_t>(kRunLegs + k)) & 0xFFFF) == (motion & 0xFFFF)) return true;
    return false;
}
uint32_t DualMoveMotion(bool running) { return g_inHand.load(std::memory_order_relaxed) ? Id(running ? kMove : kWalk) : 0; }

// quick_knife.cpp's button queries: the inventory button hidden while it is the dual pistols' key.
bool DualHidesInventory() { return g_hideInventory.load(std::memory_order_relaxed); }
// fire_rate.cpp's magazine: the duplicated gun's record in player 1's hand (its magazine doubled).
bool DualDoublesRecord(uintptr_t record) { return record && record == g_heldRecord.load(std::memory_order_relaxed); }
bool DualPistolsOn() { return g_inHand.load(std::memory_order_relaxed); }

void RegisterDualPistols() {
    LoadHolstered();
    OnFrame(Tick);
    OnRestore([] {
        const uintptr_t p = actors::InGame() ? actors::Player(0) : 0;
        const uintptr_t record = g_heldRecord.load();
        g_on = false;
        g_inHand = false;
        g_hideInventory = false;
        g_heldRecord = 0;
        // The trainer unloaded with two guns: the second's half kept (the next instance gives it back when they are split again).
        if (g_wasInHand && p && p == g_player) ShrinkMagazine(p, record);
        if (p && p == g_player) ReleaseGunEffects();
        g_wasInHand = false;
        if (g_copyMade && p == g_player) DualCopyRemove();
        g_copyMade = false;
    });
}
}  // namespace features
