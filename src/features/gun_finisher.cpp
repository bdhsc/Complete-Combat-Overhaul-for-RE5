// RESIDENT EVIL requiem's gun finishers in RE5 (user, 2026-11-17: "RE9's gun finishers: they start when I aim and shoot very close to an
// enemy (a distance slider as usual); two conditions, that distance and the next shot killing the enemy; a secondary option to tick, with a
// slider, starting the gun finisher at a share of the enemy's health (100 % = even an enemy at full health)"; "three: the handguns, the
// magnums and the two-handed weapons"; "with the dual pistols just play the handgun's"; "why don't you make the game really shoot: the
// native sound, and a round taken off the weapon too; if the weapon has no round left the finisher must not start").
//
// - The trigger (game thread, action_log.cpp HookRequestAction): player 1's fire request (action 0x1E) while he aims (0x1B..0x1E) with a
//   round in the magazine (the held record +8) and a standing Majini ahead within the distance that the shot would kill (the weapon's damage
//   of quick_knife.cpp, learnt from player 1's real hits) or under the health share: the fire refused, the pair asked (wesker_moves.cpp
//   StartGunFinisher: re4r_leon_grab_moves 25-27, the Majini's side re4_pairs_shared_origin 51-53, tools/re9_gun_pairs.py).
// - The shot (render thread, at Leon's own shot frame in the pair, wesker_moves.cpp): the game's own pieces of a shot, as the fire action
//   0x1E's update (VA 0xC89F30) makes them - the gun's shot sounds are its own motion 2's events (se_wpXX 1, and 90 for the handguns: the
//   sound log of 2026-11-17), asked here through Unit::PlaySe on the gun (its own se bank at +0x1454 as a character's), the ids its last real
//   shot asked (learnt from the sound requests, DataDir\gun_shot_sounds.ini; none learnt: 1); the round taken by the game's own magazine
//   function (cItemManager VA 0xC4C1E0, thiscall(record, n), after its infinite ammo test VA 0xC4C200 as the fire action does). The fire
//   action itself would play its own motions over the pair's.
#include "common/actors.hpp"
#include "common/features.hpp"
#include "common/game.hpp"
#include "common/log.hpp"
#include "common/mem.hpp"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <string>

namespace features {
bool IsMajiniEnemy(uintptr_t enemy);                  // parry.cpp
bool EnemyOnGround(uintptr_t enemy);                  // knife.cpp
bool DualPistolsOn();                                 // dual_pistols.cpp: two guns in player 1's hands
int GunShotDamage(uint16_t item);                     // quick_knife.cpp: a body shot's damage with that weapon (learnt, else its type's)
bool StartGunFinisher(int kind, uintptr_t target);    // wesker_moves.cpp: the pair asked for the next render frame
bool GunFinisherAvailable(int kind);                  // wesker_moves.cpp (render thread): both sides' motions loaded
bool EnsureShotSoundHook();                           // swaps.cpp: the sound request hook (the shots' sounds learnt there)

namespace {
std::atomic<bool> g_on{ false }, g_byHealth{ false };
std::atomic<float> g_distance{ 200.0f }, g_healthShare{ 30.0f };
std::atomic<bool> g_ready[3]{};          // render thread -> game thread: GunFinisherAvailable
std::atomic<DWORD> g_requested{ 0 };     // the last finisher asked (its fire refused again until it starts)

// The weapon's finisher: 0 the handguns, 1 the two-handed weapons (shotguns, rifles, sub-machine and machine guns), 2 the magnums; -1 none
// (knives, explosives, the bow, the flamethrower, the Gatling).
int GunKind(uint16_t item) {
    switch (item) {
    case 0x102: case 0x110: case 0x111: case 0x112: case 0x11E: case 0x11F: case 0x129: return 0;
    case 0x103: case 0x113: case 0x109: case 0x11D:                       // VZ61, MP5, SIG 556, AK-74
    case 0x104: case 0x116: case 0x117: case 0x119:                       // Ithaca M37, M3, Jail Breaker, Hydra
    case 0x105: case 0x11C: case 0x120: return 1;                         // S75, Dragunov, PSG-1
    case 0x10B: case 0x11A: case 0x11B: return 2;                         // S&W M29, L. Hawk, S&W M500
    default: return -1;
    }
}

// The record whose unit is in the player's hand ([P+0x2634]) and its item.
uintptr_t HeldRecord(uintptr_t p, uint16_t& item) {
    uintptr_t held = 0;
    if (!p || !mem::Read(p + 0x2634, held) || !held) return 0;
    for (int k = 0; k < 24; ++k) {
        const uintptr_t record = p + 0x21A4 + 0x30u * k;
        uintptr_t unit = 0;
        uint32_t id = 0;
        if (mem::Read(record + 0x2C, unit) && unit == held && mem::Read(record + 4, id)) {
            item = static_cast<uint16_t>(id & 0xFFFF);
            return record;
        }
    }
    return 0;
}

// ---- The guns' own shot sounds, learnt from their real shots (game thread: the sound request hook).
constexpr int kMaxIds = 4;
std::atomic<int> g_shotIds[0x40][kMaxIds]{};  // per item & 0xFF, 0 = none
std::atomic<bool> g_idsLoaded{ false }, g_idsDirty{ false };

std::wstring IdsFile() { return logx::DataDir() + L"\\gun_shot_sounds.ini"; }

void LoadIds() {
    if (g_idsLoaded.exchange(true)) return;
    std::ifstream f(IdsFile());
    std::string line;
    while (std::getline(f, line)) {
        unsigned item = 0;
        int ids[kMaxIds]{};
        const int read = sscanf_s(line.c_str(), "%x=%d,%d,%d,%d", &item, &ids[0], &ids[1], &ids[2], &ids[3]);
        if (read < 2 || item < 0x100 || item >= 0x140) continue;
        for (int i = 0; i < kMaxIds && i < read - 1; ++i) g_shotIds[item - 0x100][i] = ids[i];
    }
}

void SaveIds() {
    std::ofstream f(IdsFile(), std::ios::trunc);
    for (unsigned i = 0; i < 0x40; ++i) {
        if (!g_shotIds[i][0].load()) continue;
        char line[64];
        int n = std::snprintf(line, sizeof(line), "%04X=%d", 0x100 + i, g_shotIds[i][0].load());
        for (int k = 1; k < kMaxIds && g_shotIds[i][k].load(); ++k)
            n += std::snprintf(line + n, sizeof(line) - n, ",%d", g_shotIds[i][k].load());
        f << line << "\n";
    }
}

using PlaySeFn = void(__fastcall*)(void* unit, void* edx, int id, const float* position);
using RequestFn = bool(__fastcall*)(void* unit, void* edx, int action, int a, uintptr_t b, int c, int d);
using InfiniteFn = bool(__fastcall*)(void* manager, void* edx, uintptr_t record);
using SubRoundsFn = int(__fastcall*)(void* manager, void* edx, uintptr_t record, int count);
}  // namespace

// swaps.cpp HookSoundRequest (game thread): a request of the gun in player 1's hand while he fires (action 0x1E), on the first frames of
// the gun's own shot motion 2 - one of its shot sounds.
void NoteGunShotSound(uintptr_t unit, uint32_t id) {
    if (!g_on.load(std::memory_order_relaxed) || !unit || id == 0 || id > 0xFFFF) return;
    const uintptr_t p = actors::Player(0);
    uintptr_t held = 0;
    if (!p || !mem::Read(p + 0x2634, held) || unit != held) return;
    uint32_t action = 0, motion = 0;
    float frame = 99.0f;
    if (!mem::Read(p + 0x10E0, action) || action != 0x1E || !mem::Read(unit + 0x384, motion) || (motion & 0xFFFF) != 2 ||
        !mem::Read(unit + 0x398, frame) || frame > 1.5f)
        return;
    uint16_t item = 0;
    if (!HeldRecord(p, item) || item < 0x100 || item >= 0x140) return;
    LoadIds();
    std::atomic<int>* ids = g_shotIds[item - 0x100];
    for (int k = 0; k < kMaxIds; ++k) {
        const int known = ids[k].load();
        if (known == static_cast<int>(id)) return;
        if (!known) {
            ids[k] = static_cast<int>(id);
            g_idsDirty = true;
            LOG("gun finisher: %04X's shot sound %u learnt", item, id);
            return;
        }
    }
}

// wesker_moves.cpp, at the pair's shot frame (render thread): the shot of the gun in player 1's hand, as the game makes it.
bool GunFinisherShot(uintptr_t p) {
    uint16_t item = 0;
    const uintptr_t record = HeldRecord(p, item);
    uintptr_t gun = 0;
    if (!p || !record || !mem::Read(p + 0x2634, gun) || !gun) {
        LOG("gun finisher: no gun in player 1's hand at the shot");
        return false;
    }
    // The gun's own shot (user, 2026-11-17: "add the flames on the finishers too"): its action 0xA, as the fire action's update asks it at
    // each shot (VA 0xC8A15D: the unit's request, vtable +0xDC, (0xA, 0, 0, -1, 0)) - its setup VA 0xCF1CE0 sets the gun's own shot motion
    // 2 (0x29: the Dragunov's other case), whose events make the flash, the sound and the case; no bullet (the player's fire action makes
    // it). Refused: the learnt sounds alone, through Unit::PlaySe.
    bool fired = false;
    uintptr_t vtable = 0, request = 0;
    if (mem::Read(gun, vtable) && vtable && mem::Read(vtable + 0xDC, request) && request) {
        __try {
            fired = reinterpret_cast<RequestFn>(request)(reinterpret_cast<void*>(gun), nullptr, 0x0A, 0, 0, -1, 0);
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            fired = false;
        }
    }
    // Its frame-0 events (the shot's bang and flash) do not play when the trainer asks the action (its pump / case at 42 / 54 do: the
    // sound log, 2026-11-17 night): the bang from its learnt shot sounds, whatever the action did.
    int played[kMaxIds]{}, count = 0;
    {
        LoadIds();
        float at[3]{};
        mem::SafeRead(reinterpret_cast<void*>(p + 0x30), at, sizeof(at));
        at[1] += 140.0f;
        if (item >= 0x100 && item < 0x140)
            for (int k = 0; k < kMaxIds; ++k)
                if (const int id = g_shotIds[item - 0x100][k].load()) played[count++] = id;
        if (!count) played[count++] = 1;  // every gun's shot (se_wp02 1, se_wp04 1)
        for (int k = 0; k < count; ++k) {
            __try {
                reinterpret_cast<PlaySeFn>(mem::Rva(0x7570E0))(reinterpret_cast<void*>(gun), nullptr, played[k], at);
            } __except (EXCEPTION_EXECUTE_HANDLER) {
                LOG("gun finisher: the gun's sound %d failed", played[k]);
            }
        }
    }
    // The round: the game's infinite ammo test (the trainer's knife slot gun hooks it), then its magazine function.
    void* const manager = reinterpret_cast<void*>(p + 0x21A0);
    bool infinite = false;
    int32_t before = 0, after = 0;
    mem::Read(record + 8, before);
    __try {
        infinite = reinterpret_cast<InfiniteFn>(mem::Rva(0x84C200))(manager, nullptr, record);
        if (!infinite && before > 0) reinterpret_cast<SubRoundsFn>(mem::Rva(0x84C1E0))(manager, nullptr, record, 1);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        LOG("gun finisher: the magazine function failed");
    }
    mem::Read(record + 8, after);
    LOG("gun finisher: %04X fires (its shot action %s, %d learnt sound%s, first %d), magazine %d -> %d%s", item, fired ? "asked" : "refused",
        count, count > 1 ? "s" : "", played[0], before, after, infinite ? " (infinite)" : "");
    return true;
}

// action_log.cpp HookRequestAction (game thread): player 1's fire request becomes a gun finisher (true: refused, the finisher asked).
bool GunFinisherRefusesFire(uintptr_t p, int action) {
    if (action != 0x1E || !g_on.load(std::memory_order_relaxed) || !p || p != actors::Player(0)) return false;
    const DWORD now = GetTickCount();
    if (static_cast<int32_t>(now - g_requested.load()) < 400) return true;  // the finisher asked, not started yet
    uint32_t current = 0;
    int16_t myHealth = 0;
    if (!mem::Read(p + 0x10E0, current) || current < 0x1B || current > 0x1E || !actors::OnFoot(p) || !mem::Read(p + 0x1364, myHealth) ||
        myHealth <= 1)
        return false;
    uint16_t item = 0;
    const uintptr_t record = HeldRecord(p, item);
    const int kind = !record ? -1 : DualPistolsOn() ? 0 : GunKind(item);
    if (kind < 0 || !g_ready[kind].load(std::memory_order_relaxed)) return false;
    int32_t rounds = 0;
    if (!mem::Read(record + 8, rounds) || rounds <= 0) return false;  // no round: the game's own (the empty click, the reload)
    float me[3]{}, aimYaw = 0.0f;
    if (!mem::SafeRead(reinterpret_cast<void*>(p + 0x30), me, sizeof(me)) || !mem::Read(p + 0x2A10, aimYaw)) return false;
    const float reach = g_distance.load(std::memory_order_relaxed);
    const int damage = GunShotDamage(item);
    const bool byHealth = g_byHealth.load(std::memory_order_relaxed);
    const float share = g_healthShare.load(std::memory_order_relaxed);
    uintptr_t best = 0;
    float bestDistance = 1e9f;
    for (uintptr_t e : actors::Enemies()) {
        int16_t health = 0, maxHealth = 0;
        float at[3]{};
        if (!IsMajiniEnemy(e) || !mem::Read(e + 0x1364, health) || health <= 0 || EnemyOnGround(e) ||
            !mem::SafeRead(reinterpret_cast<void*>(e + 0x30), at, sizeof(at)) || std::fabs(at[1] - me[1]) > 60.0f)
            continue;
        const float dx = at[0] - me[0], dz = at[2] - me[2], distance = std::hypot(dx, dz);
        if (distance > reach || distance >= bestDistance) continue;
        if (std::fabs(std::remainder(std::atan2(dx, dz) - aimYaw, 6.2831853f)) > 0.61f) continue;  // within 35 degrees of his aim
        mem::Read(e + 0x1366, maxHealth);
        const bool lethal = damage > 0 && health <= damage;
        const bool weak = byHealth && maxHealth > 0 && static_cast<float>(health) <= static_cast<float>(maxHealth) * share / 100.0f;
        if (!lethal && !weak) continue;
        best = e;
        bestDistance = distance;
    }
    if (!best || !StartGunFinisher(kind, best)) return false;
    g_requested = now ? now : 1;
    int16_t health = 0;
    mem::Read(best + 0x1364, health);
    static constexpr const char* kKinds[3] = { "handgun", "two-handed", "magnum" };
    LOG("gun finisher: %04X (%s) on %08X at %.0f cm, health %d (a shot %d), %d round%s: the fire refused, the pair asked", item, kKinds[kind],
        static_cast<unsigned>(best), bestDistance, health, damage, rounds, rounds > 1 ? "s" : "");
    return true;
}

void RegisterGunFinisher() {
    // Both sides' motions loaded (render thread), the learnt sounds saved now and then.
    OnFrame([] {
        static ULONGLONG next = 0;
        if (!g_on.load(std::memory_order_relaxed) || GetTickCount64() < next) return;
        next = GetTickCount64() + 1000;
        for (int kind = 0; kind < 3; ++kind) g_ready[kind] = actors::InGame() && GunFinisherAvailable(kind);
        if (g_idsDirty.exchange(false)) SaveIds();
    });
    Feature& gun = Add({ .id = "melee.re9_gun_finisher", .name = "Gun Finishers (RE9) : achever un ennemi à bout portant",
          .help = "En visant, un tir sur un Majini debout tout près de Chris (le curseur : la distance) que ce tir tuerait joue le Gun Finisher "
                  "de Resident Evil Requiem à la place : celui des pistolets (aussi avec deux pistolets), des armes à deux mains (fusils à "
                  "pompe, fusils, mitraillettes et mitrailleuses) ou des magnums. Le tir est celui du jeu : le son de l'arme et une balle de "
                  "son chargeur ; sans balle dans le chargeur, pas de Gun Finisher. Les dégâts d'un tir sont ceux que l'arme a faits à tes "
                  "derniers tirs.",
          .category = "Mêlée", .kind = Kind::Toggle,
          .set = [](bool on) {
              if (on && !EnsureShotSoundHook()) LOG("gun finisher: no sound request hook, the guns' shot sounds not learnt");
              g_on = on;
              return true;
          },
          .available = [] { return game::IsSupported(); },
          .value = 200.0f, .valueMin = 50.0f, .valueMax = 400.0f, .valueFormat = "%.0f cm" });
    Feature* const gp = &gun;
    gun.tick = [gp] { g_distance.store(gp->value, std::memory_order_relaxed); };
    Feature& health = Add({ .id = "melee.re9_gun_finisher_health", .name = "Gun Finishers : aussi sous un pourcentage de vie",
          .help = "Avec « Gun Finishers (RE9) » : le Gun Finisher se joue aussi sur un ennemi dont la vie est sous ce pourcentage de son "
                  "maximum, même si le tir ne le tuerait pas (100 % : n'importe quel ennemi, même à pleine vie). Le Gun Finisher le tue.",
          .category = "Mêlée", .kind = Kind::Toggle,
          .set = [](bool on) {
              g_byHealth = on;
              return true;
          },
          .available = [] { return game::IsSupported(); },
          .value = 30.0f, .valueMin = 1.0f, .valueMax = 100.0f, .valueFormat = "%.0f %%" });
    Feature* const hp = &health;
    health.tick = [hp] { g_healthShare.store(hp->value, std::memory_order_relaxed); };
}
}  // namespace features
