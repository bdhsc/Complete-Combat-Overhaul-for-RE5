// Ammunition crates in the Ndesu's arena (user, 2026-11-22: "could breakable crates be placed in the arena to spawn ammunition? once the
// fight's details are tuned it will still be impossible to beat on foot for lack of ammunition"; 2026-11-23: "the real crates first, if it
// is complicated we change" - "not barrels: they explode").
// The crate: the Mercenaries' wooden crate uOm0890 (uOmBreak -> uOmHavok -> uObjModel, DTI RVA 0xDF8134, archive Image\Archive\uOm0890.arc;
// the explosive barrels are uOm0886), made as the level's layout loader makes its objects (sObjModel [RVA 0xDB2720] vtable +0x2C - the recipe
// of the former coop_jump_spots.cpp, MODLOG "objects of a level"). Broken, a uOmBreak's break action (VA 0xA95100) calls sItem's drop
// (VA 0x7C0F20, thiscall([RVA 0xDB2200], object, 1, 1, 1), ret 0x10): the object's own set item from the layout, else (its last argument)
// one drawn from the drop table (VA 0x7C0EB0 -> 0x7C0CA0 -> the table VA 0x7BF450, knife_icon.cpp's HookDrop). Inside that drop for one of
// our crates, the table's choice becomes the ammunition of one of the players' guns (inventory.cpp PickCrateAmmo).
// First step: a test action making one crate before Chris (Diagnostic), to see it made, broken and its drop (user-verified 2026-11-23: "the
// crates work"). Then "Combat du Ndesu : caisses de munitions" (user: "fixed places, at each kneel"): the user's own places (made with the
// test action, read live), crates there at each of its kneels where none is whole; each place fitted once a fight (user: "the test's
// placing is not precise: some overlap the scenery or invisible walls, some touch each other - keep them about where I put them but make
// them touch nothing"): apart by 115 cm (their corners 51 cm from their centre; done once from the places), and pushed off what the game's
// ledge probe meets within 60 cm round each (env_exec.cpp EnvProbe, 16 ways at two heights: the walls the players collide with).
#include "common/actors.hpp"
#include "common/features.hpp"
#include "common/game.hpp"
#include "common/log.hpp"
#include "common/mem.hpp"
#include "features/env_exec.hpp"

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
bool LoadWeaponArchive(const char* name);                  // inventory.cpp: Image\Archive\<name>, kept loaded
const char* UnitClassName(uintptr_t object);               // parry.cpp: its DTI class name
bool PickCrateAmmo(uint16_t& ammo, int& amount);           // inventory.cpp: one of the players' guns' ammunition
bool EnsureDropHook();                                     // knife_icon.cpp: the drop table's hook (asks CrateDropOverride)
int FillPlayersMagazines();                                // inventory.cpp: every gun of both players loaded to its magazine
bool HealingWanted();                                      // inventory.cpp: player 1 has none, none lies around

namespace {
constexpr uintptr_t kCrateDti = 0xDF8134;  // uOm0890 (RVA)
constexpr uintptr_t kObjModel = 0xDB2720;  // sObjModel (RVA of its pointer)
constexpr float kAhead = 200.0f;           // cm before player 1

uintptr_t Va(uintptr_t rva) { return reinterpret_cast<uintptr_t>(mem::Rva(rva)); }

std::atomic<bool> g_spawnAsked{ false };
std::mutex g_cratesLock;
std::vector<uintptr_t> g_crates;           // the crates made here (game thread mostly)
thread_local bool t_crateDrop = false;     // inside sItem's drop for one of them

bool OurCrate(uintptr_t object) {
    std::lock_guard<std::mutex> lock(g_cratesLock);
    return object && std::find(g_crates.begin(), g_crates.end(), object) != g_crates.end();
}

void RememberCrate(uintptr_t object) {
    std::lock_guard<std::mutex> lock(g_cratesLock);
    g_crates.push_back(object);
    if (g_crates.size() > 64) g_crates.erase(g_crates.begin());
}

// A crate made as the layout loader makes an object (game thread).
uintptr_t SpawnCrate(const float (&at)[3], float yaw) {
    const uintptr_t dti = Va(kCrateDti);
    uintptr_t name = 0, om = 0, vtable = 0, create = 0;
    char text[8]{};
    if (!mem::Read(dti + 4, name) || !name || !mem::SafeRead(reinterpret_cast<void*>(name), text, sizeof(text)) ||
        std::strcmp(text, "uOm0890") != 0) {
        LOG("arena crates: the uOm0890 DTI is not at %08X", static_cast<unsigned>(dti));
        return 0;
    }
    if (!LoadWeaponArchive("uOm0890")) {
        LOG("arena crates: its archive uOm0890 did not load");
        return 0;
    }
    if (!mem::Read(Va(kObjModel), om) || !om || !mem::Read(om, vtable) || !mem::Read(vtable + 0x2C, create) || !create) return 0;
    using HandleFn = bool(__fastcall*)(uintptr_t om, void* edx, uintptr_t dti);
    using CreateFn = uintptr_t(__fastcall*)(uintptr_t om, void* edx, uintptr_t dti, int line, int mode, int handle);
    using AreaFn = void(__fastcall*)(uintptr_t areas, void* edx, uintptr_t object);
    uintptr_t object = 0;
    __try {
        const bool handle = reinterpret_cast<HandleFn>(mem::Rva(0x3E0F30))(om, nullptr, dti);
        object = reinterpret_cast<CreateFn>(create)(om, nullptr, dti, 0xC, 1, handle ? 1 : 0);
        if (!object) return 0;
        mem::Write<int32_t>(object + 0xD50, -1);
        mem::Write<int32_t>(object + 0xD54, -1);
        uint8_t set = 0;
        if (mem::Read(object + 0xFAC, set) && !set) {
            mem::Write<uint32_t>(object + 0x120, 0x8020);
            mem::Write<uint8_t>(object + 0xFAC, 1);
        }
        mem::Write<uint16_t>(object + 0x20, 4);
        mem::Write<uint32_t>(object + 0xD78, 1);  // the drop test's (CanDrop below)
        mem::SafeWrite(reinterpret_cast<void*>(object + 0x30), at, sizeof(at));
        const float quat[4] = { 0.0f, std::sin(yaw * 0.5f), 0.0f, std::cos(yaw * 0.5f) };
        mem::SafeWrite(reinterpret_cast<void*>(object + 0x40), quat, sizeof(quat));
        uintptr_t game = 0, areas = 0;
        if (mem::Read(Va(0xE34578), game) && game && mem::Read(game + 0x3830, areas) && areas)
            reinterpret_cast<AreaFn>(mem::Rva(0x32CD00))(areas, nullptr, object);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        LOG("arena crates: the creation failed");
        return 0;
    }
    RememberCrate(object);
    LOG("arena crates: uOm0890 %08X made at (%.0f, %.0f, %.0f)", static_cast<unsigned>(object), at[0], at[1], at[2]);
    return object;
}

// sItem's drop (VA 0x7C0F20): one of our crates' drop marked for the table's hook.
using DropFromFn = uintptr_t(__fastcall*)(void* items, void* edx, void* unit, int a, int b, int random);
DropFromFn g_dropFrom = nullptr;

uintptr_t NdesuBody();  // below

uintptr_t __fastcall HookDropFrom(void* items, void* edx, void* unit, int a, int b, int random) {
    // Ours, or any wooden crate while the Ndesu is there (its arena: user, 2026-11-23, "I got money from a crate: only ammunition and
    // healing in this arena's crates" - one an earlier trainer instance made, no longer known to this one).
    const char* name = UnitClassName(reinterpret_cast<uintptr_t>(unit));
    const bool ours = OurCrate(reinterpret_cast<uintptr_t>(unit)) || (name && std::strcmp(name, "uOm0890") == 0 && NdesuBody());
    if (ours) t_crateDrop = true;
    const uintptr_t made = g_dropFrom(items, edx, unit, a, b, random);
    if (ours) {
        t_crateDrop = false;
        LOG("arena crates: crate %08X broken, its drop %08X", static_cast<unsigned>(reinterpret_cast<uintptr_t>(unit)),
            static_cast<unsigned>(made));
    }
    return made;
}

bool EnsureDropFromHook() {
    if (g_dropFrom) return true;
    uint8_t* const target = mem::Rva(0x3C0F20);
    static constexpr uint8_t kExpected[] = { 0xA1, 0xA4, 0x40, 0x23, 0x01, 0x8B, 0x80, 0x2C, 0x04, 0x01, 0x00 };
    if (!mem::IsGameCode(target, sizeof(kExpected)) || std::memcmp(target, kExpected, sizeof(kExpected)) != 0) {
        LOG("arena crates: sItem's drop has unexpected bytes %s", mem::Hex(target, sizeof(kExpected)).c_str());
        return false;
    }
    void* original = nullptr;
    const MH_STATUS created = MH_CreateHook(target, reinterpret_cast<void*>(&HookDropFrom), &original);
    if ((created != MH_OK && created != MH_ERROR_ALREADY_CREATED) || MH_EnableHook(target) != MH_OK) return false;
    g_dropFrom = reinterpret_cast<DropFromFn>(original);
    LOG("arena crates: sItem's drop hooked at %p", target);
    return true;
}

// The user's places in the Ndesu's arena (room 0x6F; world cm, the facing they were made with), 2026-11-23, already apart by 115 cm.
// `wall`: a direction (degrees) the crate is moved along up to the wall there, 60 cm off it (user: "move back the crate against me, I put
// it too far from the wall facing me" - the one at (3821, -5607), he faced 146 degrees); NAN none. Two removed (user: "too many crates in
// all: remove the two right in front of me" - (2886, -4983) and (2891, -4867), pushed 2 m out of the scenery to (3095, -4988) / (3097,
// -4873)), then the one at (2802, -5081) (user: "the one right in front too"), then the one moved to its wall (3821, -5607), then (4571, -6253) (pushed out of the scenery to (4466, -6026)): 15 places. The three by (4846, -4218), (4731, -4259), (4955, -4177) moved 30 cm towards where the user stood (4937, -4564)
// (user: "in the invisible wall": the probe does not see it), then 20 cm to the user's right and the leftmost 15 cm more towards him
// (user: "the leftmost is still in the invisible wall"; he faced the three from (4985, -4412), -39 degrees).
struct CratePlace {
    float x, z, yaw, wall;
    bool fixed = false;  // the user's own place as it is: no push off the scenery (set from where the fitting had put it)
};
constexpr float kNoWall = NAN;
constexpr CratePlace kPlaces[] = {
    { 5396.0f, -5322.0f, 81.0f, kNoWall },  { 2829.0f, -4724.0f, -79.0f, kNoWall }, { 5288.0f, -5218.0f, 81.0f, kNoWall },
    { 4695.0f, -6254.0f, 147.0f, kNoWall, true }, { 4704.0f, -6169.0f, 141.0f, kNoWall, true },
    { 2832.0f, -5193.0f, -94.0f, kNoWall }, { 2829.0f, -5433.0f, -94.0f, kNoWall },
    { 2831.0f, -5313.0f, -91.0f, kNoWall } /* between the two before it (user) */, { 4931.0f, -4262.0f, -3.0f, kNoWall },
    { 4753.0f, -4318.0f, -14.0f, kNoWall }, { 5255.0f, -5104.0f, 81.0f, kNoWall },
    { 3718.0f, -5768.0f, 146.0f, kNoWall, true }, { 4843.0f, -4290.0f, -14.0f, kNoWall },
    { 3490.0f, -5772.0f, 146.0f, kNoWall, true }, { 5164.0f, -4849.0f, 81.0f, kNoWall },
    // A row of three side by side where the user stood (3642, -4447), across his view (8 degrees), 15 cm between them (user).
    { 3728.0f, -4459.0f, 8.0f, kNoWall, true }, { 3642.0f, -4447.0f, 8.0f, kNoWall, true }, { 3556.0f, -4435.0f, 8.0f, kNoWall, true },
};
constexpr int kPlaceCount = static_cast<int>(sizeof(kPlaces) / sizeof(kPlaces[0]));
constexpr float kClear = 60.0f;    // cm from a crate's centre to anything
constexpr float kApartFixed = 80.0f;  // between two of the user's fixed places (his row: 15 cm between crates square to it)
constexpr float kApart = 100.0f;   // between two crates' centres (115 undid the user's own shifts; theirs nearly square to each other)
// Off the scenery by this much at most (user: "keep them about where I put them"; uncapped, four moved 1.4 to 2.5 m - held to 60 cm they
// stayed in the walls: user, "I still see crates in the wall"): the probe's whole push, 3 m at most.
constexpr float kMaxPush = 300.0f;
std::atomic<bool> g_cratesOn{ false };
float g_fitted[kPlaceCount][2] = {};
uintptr_t g_fittedFor = 0;          // the Ndesu fought when they were fitted
uintptr_t g_placeCrate[kPlaceCount] = {};
bool g_wasKneeling = false;

// Its places pushed off the walls (three passes, each place by the sum of what it met), then apart again (game thread).
void FitPlaces(float floor) {
    for (int k = 0; k < kPlaceCount; ++k) g_fitted[k][0] = kPlaces[k].x, g_fitted[k][1] = kPlaces[k].z;
    // Against its wall first: the nearest of two sweeps (30 / 90 cm up) along its direction, 4 m at most.
    for (int k = 0; k < kPlaceCount; ++k) {
        if (std::isnan(kPlaces[k].wall)) continue;
        const float yaw = kPlaces[k].wall / 57.29578f, at[3] = { g_fitted[k][0], floor, g_fitted[k][1] };
        float nearest = 1e9f;
        for (const float height : { 30.0f, 90.0f }) {
            EnvHit hit;
            if (EnvProbe(at, yaw, height, 400.0f, 5.0f, hit))
                nearest = std::min(nearest, std::hypot(hit.point[0] - at[0], hit.point[2] - at[2]) + 5.0f);
        }
        if (nearest < 1e8f && nearest > kClear) {
            g_fitted[k][0] += std::sin(yaw) * (nearest - kClear);
            g_fitted[k][1] += std::cos(yaw) * (nearest - kClear);
            LOG("arena crates: place %d moved %.0f cm to its wall (%.0f cm away) at (%.0f, %.0f)", k + 1, nearest - kClear, nearest,
                g_fitted[k][0], g_fitted[k][1]);
        } else {
            LOG("arena crates: place %d: no wall within 4 m along %.0f degrees (or already against it: %.0f cm)", k + 1, kPlaces[k].wall,
                nearest);
        }
    }
    for (int k = 0; k < kPlaceCount; ++k) {
        if (kPlaces[k].fixed) continue;
        float moved = 0.0f;
        const float start[2] = { g_fitted[k][0], g_fitted[k][1] };
        for (int pass = 0; pass < 3; ++pass) {
            float push[2] = {};
            for (int w = 0; w < 16; ++w) {
                const float yaw = w * 6.2831853f / 16.0f;
                for (const float height : { 30.0f, 90.0f }) {
                    const float at[3] = { g_fitted[k][0], floor, g_fitted[k][1] };
                    EnvHit hit;
                    if (!EnvProbe(at, yaw, height, kClear, 5.0f, hit)) continue;
                    const float d = std::hypot(hit.point[0] - at[0], hit.point[2] - at[2]) + 5.0f;
                    if (d >= kClear) continue;
                    push[0] -= std::sin(yaw) * (kClear - d) / 2.0f;  // half: each wall seen at both heights
                    push[1] -= std::cos(yaw) * (kClear - d) / 2.0f;
                }
            }
            const float len = std::hypot(push[0], push[1]);
            if (len < 1.0f) break;
            g_fitted[k][0] += push[0];
            g_fitted[k][1] += push[1];
            moved += len;
        }
        const float dx = g_fitted[k][0] - start[0], dz = g_fitted[k][1] - start[1], off = std::hypot(dx, dz);
        if (off > kMaxPush) {
            g_fitted[k][0] = start[0] + dx / off * kMaxPush;
            g_fitted[k][1] = start[1] + dz / off * kMaxPush;
            LOG("arena crates: place %d: its push off the scenery (%.0f cm) held to %.0f cm", k + 1, off, kMaxPush);
        }
        if (moved >= 1.0f)
            LOG("arena crates: place %d (%.0f, %.0f) moved %.0f cm off the scenery to (%.0f, %.0f)", k + 1, kPlaces[k].x, kPlaces[k].z, moved,
                g_fitted[k][0], g_fitted[k][1]);
    }
    for (int i = 0; i < kPlaceCount; ++i)
        for (int j = i + 1; j < kPlaceCount; ++j) {
            const float dx = g_fitted[j][0] - g_fitted[i][0], dz = g_fitted[j][1] - g_fitted[i][1], d = std::hypot(dx, dz);
            const float apart = kPlaces[i].fixed && kPlaces[j].fixed ? kApartFixed : kApart;
            if (d >= apart || d < 0.01f) continue;
            const float push = (apart - d) / 2.0f + 0.5f;
            g_fitted[i][0] -= dx / d * push, g_fitted[i][1] -= dz / d * push;
            g_fitted[j][0] += dx / d * push, g_fitted[j][1] += dz / d * push;
            LOG("arena crates: places %d and %d put apart (%.0f cm)", i + 1, j + 1, d);
        }
}

// A level object still alive: in sObjModel's list. A crate broken and gone leaves its pointer in our lists, its memory freed: every read
// of it faulted (caught, but each fault cost - read every frame on a few dozen of them, the game fell to 20 FPS: user, 2026-11-23).
bool LiveObject(uintptr_t object) {
    uintptr_t om = 0, array = 0;
    uint32_t count = 0;
    if (!object || !mem::Read(Va(kObjModel), om) || !om || !mem::Read(om + 0x24, count) || !mem::Read(om + 0x30, array) || !array ||
        count > 4096)
        return false;
    for (uint32_t i = 0; i < count; ++i) {
        uintptr_t o = 0;
        if (mem::Read(array + 4 * i, o) && o == object) return true;
    }
    return false;
}

bool Whole(uintptr_t crate) {
    const char* name = crate && LiveObject(crate) ? UnitClassName(crate) : nullptr;
    int16_t health = 0;
    return name && std::strcmp(name, "uOm0890") == 0 && mem::Read(crate + 0x1364, health) && health > 0;
}

// A whole crate already within 50 cm of a place (made by an earlier trainer instance, or twice): taken instead of a new one.
uintptr_t CrateAt(float x, float z) {
    uintptr_t om = 0, array = 0;
    uint32_t count = 0;
    if (!mem::Read(Va(kObjModel), om) || !om || !mem::Read(om + 0x24, count) || !mem::Read(om + 0x30, array) || !array || count > 4096)
        return 0;
    for (uint32_t i = 0; i < count; ++i) {
        uintptr_t o = 0;
        float at[3]{};
        if (!mem::Read(array + 4 * i, o) || !Whole(o) || !mem::SafeRead(reinterpret_cast<void*>(o + 0x30), at, sizeof(at))) continue;
        if (std::hypot(at[0] - x, at[2] - z) < 50.0f) return o;
    }
    return 0;
}

uintptr_t NdesuBody() {
    for (const uintptr_t e : actors::Enemies()) {
        const char* name = UnitClassName(e);
        if (name && std::strcmp(name, "uEm45") == 0) return e;
    }
    return 0;
}

// At the fight's start on foot (user, 2026-11-23: "they must appear at the fight's start too": the first frame on foot in its arena with
// this Ndesu - a checkpoint's restart is a new one) and at each of its kneels (PlagaWait 0x1B begun): a crate at each place without a
// whole one.
uintptr_t g_loadedFor = 0;  // the Ndesu whose fight on foot has had its magazines filled

void TickKneelCrates(bool arenaFoot) {
    if (!arenaFoot) {
        g_wasKneeling = false;
        return;
    }
    const uintptr_t body = NdesuBody();
    // Its fight on foot begun: both players' guns loaded (whatever the crates' option).
    if (body && g_loadedFor != body) {
        g_loadedFor = body;
        LOG("arena crates: the fight on foot begins: %d gun(s) loaded to their magazine", FillPlayersMagazines());
    }
    if (!g_cratesOn.load(std::memory_order_relaxed)) {
        g_wasKneeling = false;
        return;
    }
    uint32_t action = 0;
    // Its kneel is PlagaWait 1B (after its damage 19: 8-10 s down, its main plaga out); 1A (after its body's health ran out) only lets its
    // small parasites out, standing (user, 2026-11-23: "the crates came back but it was not kneeling, it only let the small parasites
    // out"; the log: 17 -> 1A at 08:08:51, 19 -> 1B at 08:09:05).
    const bool kneeling = body && mem::Read(body + 0x10E0, action) && action == 0x1B;
    const bool begun = kneeling && !g_wasKneeling;
    g_wasKneeling = kneeling;
    const bool start = body && g_fittedFor != body;
    // One set only, at the fight's start (user, 2026-11-23: "remove the respawn at each kneel, one set of crates should be enough").
    (void)begun;
    if (!start) return;
    if (!EnsureDropFromHook() || !EnsureDropHook()) return;
    const uintptr_t p = actors::Player(0);
    float me[3]{};
    if (!p || !mem::SafeRead(reinterpret_cast<void*>(p + 0x30), me, sizeof(me))) return;
    if (g_fittedFor != body) {
        FitPlaces(me[1]);
        g_fittedFor = body;
        for (uintptr_t& c : g_placeCrate) c = 0;
    }
    int made = 0;
    for (int k = 0; k < kPlaceCount; ++k) {
        if (Whole(g_placeCrate[k])) continue;
        if (const uintptr_t there = CrateAt(g_fitted[k][0], g_fitted[k][1])) {
            g_placeCrate[k] = there;
            RememberCrate(there);  // its drop given ammunition too
            continue;
        }
        const float at[3] = { g_fitted[k][0], me[1], g_fitted[k][1] };
        g_placeCrate[k] = SpawnCrate(at, kPlaces[k].yaw / 57.29578f);
        if (g_placeCrate[k]) ++made;
    }
    LOG("arena crates: %s: %d crate(s) put at their places", start ? "the fight on foot begins" : "the Ndesu kneels", made);
}

bool AskCrate() {
    if (!actors::InGame() || !actors::Player(0)) return false;
    if (!EnsureDropFromHook() || !EnsureDropHook()) return false;
    g_spawnAsked = true;
    return true;
}
}  // namespace

// knife_icon.cpp's HookDrop, after the table's own choice: inside one of our crates' drop, ammunition of one of the players' guns, or one
// time in four a healing item (user: "only ammunition and healing"): a green herb (70 %), a mixed green + green (20 %), the first aid
// spray (10 %).
bool CrateDropOverride(uint32_t* id, uint32_t* amount) {
    if (!t_crateDrop || !id || !amount) return false;
    static uint32_t seed = GetTickCount() | 1;
    seed ^= seed << 13, seed ^= seed >> 17, seed ^= seed << 5;
    uint16_t ammo = 0;
    int count = 0;
    const bool gun = PickCrateAmmo(ammo, count);  // none: healing (never the table's own: money...)
    // Healing only when player 1 has none and none lies around (user: "half the crates gave healing, not enough rounds"), then one time
    // in two; else ammunition.
    if ((HealingWanted() && seed % 100 < 50) || !gun) {
        const uint32_t roll = (seed >> 8) % 100;
        // The green herb as 0x0305, not 0x0301: after the table the drop manager (VA 0x7C0D24) turns 0x0301 / 0x0302 into small gold 0x0402
        // in some modes when [stage + 0x273C8] is 3 (the difficulty: the user's, "I got lots of money"); 0x0305 / 0x0307 / 0x0304 kept.
        const uint16_t heal = roll < 70 ? 0x0305 : roll < 90 ? 0x0307 : 0x0304;
        char archive[16];
        std::snprintf(archive, sizeof(archive), "uIt%04x", heal);
        LoadWeaponArchive(archive);
        LOG("arena crates: the drop %04X x%u becomes the healing item %04X", *id & 0xFFFF, *amount, heal);
        *id = heal;
        *amount = 1;
        return true;
    }

    LOG("arena crates: the drop %04X x%u becomes %04X x%d", *id & 0xFFFF, *amount, ammo, count);
    *id = ammo;
    *amount = static_cast<uint32_t>(count);
    return true;
}

// Their drop allowed (user, 2026-11-23: "they spawn but nothing appears when I break them"; no drop call came): the break's test VA
// 0xA940A0 wants its byte +0x19F4 set (1 on ours) and its +0xD78 at 1 - the layout's, 0 on ours (read live). Held at 1 while each is whole
// (its class checked first: a broken crate's memory may be reused).
void KeepCratesDroppable() {
    // The level's live objects once (a few dozen), our crates no longer among them forgotten.
    std::vector<uintptr_t> live;
    uintptr_t om = 0, array = 0;
    uint32_t count = 0;
    if (mem::Read(Va(kObjModel), om) && om && mem::Read(om + 0x24, count) && mem::Read(om + 0x30, array) && array && count <= 4096) {
        live.resize(count);
        if (!mem::SafeRead(reinterpret_cast<void*>(array), live.data(), count * sizeof(uintptr_t))) live.clear();
    }
    std::lock_guard<std::mutex> lock(g_cratesLock);
    g_crates.erase(std::remove_if(g_crates.begin(), g_crates.end(),
                                  [&](uintptr_t c) { return std::find(live.begin(), live.end(), c) == live.end(); }),
                   g_crates.end());
    // Every whole wooden crate of the arena (all ours there: back on foot after a turret, ours are forgotten but kept droppable).
    for (const uintptr_t crate : live) {
        const char* name = crate ? UnitClassName(crate) : nullptr;
        int16_t health = 0;
        if (!name || std::strcmp(name, "uOm0890") != 0 || !mem::Read(crate + 0x1364, health) || health <= 0) continue;
        uint32_t flag = 0;
        if (mem::Read(crate + 0xD78, flag) && flag != 1) mem::Write<uint32_t>(crate + 0xD78, 1);
    }
}

// inventory.cpp's NdesuOnFootTick (game thread, every frame; `arenaFoot`: player 1 on foot in the Ndesu's arena): a crate asked, the
// crates kept droppable, the kneels' crates.
void ArenaCratesTick(bool arenaFoot) {
    // Only while on foot in its arena (user, 2026-11-23: the game crashed after the ending's cutscene, before the chapter's results: its
    // objects torn down, a crate's flag written every frame then may have hit one being freed); out of it our crates forgotten.
    if (!arenaFoot) {
        std::lock_guard<std::mutex> lock(g_cratesLock);
        g_crates.clear();
        for (uintptr_t& c : g_placeCrate) c = 0;
    } else {
        KeepCratesDroppable();
    }
    TickKneelCrates(arenaFoot);
    if (!g_spawnAsked.exchange(false)) return;
    const uintptr_t p = actors::InGame() ? actors::Player(0) : 0;
    float at[3]{}, x = 0.0f, z = 0.0f;
    if (!p || !mem::SafeRead(reinterpret_cast<void*>(p + 0x30), at, sizeof(at)) || !mem::Read(p + 0xC0, x) || !mem::Read(p + 0xC8, z)) return;
    const float yaw = std::atan2(x, z);
    const float place[3] = { at[0] + std::sin(yaw) * kAhead, at[1], at[2] + std::cos(yaw) * kAhead };
    SpawnCrate(place, yaw);
}

void RegisterArenaCrates(const char* category) {
    Add({ .id = "vehicle.ndesu_crates", .name = "Combat du Ndesu : caisses de munitions",
          .help = "Pendant le combat à pied contre le Ndesu, des caisses en bois cassables (celles des Mercenaires) apparaissent à "
                  "leurs places autour de l'arène au début du combat. Cassée, une caisse lâche des munitions d'une des armes des joueurs ; un soin "
                  "(herbe verte, herbe verte + verte ou spray) seulement quand le joueur 1 n'en a aucun et qu'aucun ne traîne au sol.",
          .category = category, .kind = Kind::Toggle,
          .set = [](bool on) {
              g_cratesOn = on;
              return true;
          },
          .available = [] { return game::IsSupported(); } });
    Add({ .id = "test.arena_crate", .name = "Test : une caisse de munitions devant Chris",
          .help = "Recherche pour les caisses de munitions de l'arène du Ndesu : fait apparaître devant Chris la caisse en bois cassable "
                  "des Mercenaires ; cassée, elle lâche des munitions d'une des armes des joueurs (journal : « arena crates »).",
          .category = "Diagnostic", .kind = Kind::Action,
          .run = [] { return AskCrate(); },
          .available = [] { return game::IsSupported() && actors::InGame(); } });
}

}  // namespace features
