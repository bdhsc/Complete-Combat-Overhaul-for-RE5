// New melee weapons as real items (user, 2026-11-18: "import RE9's two axes into RE5 and create new objects that can be spawned, added to
// the lists of what can go into the sheath or the inventory"; "the five RE4 Remake knives too").
//
// RE5's weapon tables keep free ids. Only weapon ids below 0x150 work: the game tests that limit in 22 places (the upgrade getters -
// firepower RVA 0x634A30, reload RVA 0x634A70, magazine RVA 0x3BBBA0 return 0 above -, the weapons' actions, the checkpoint save...). Free
// below it (2026-11-18, the class hash table, the archives and the code read live): 0x0118, 0x0128, 0x012A have no class at all; 0x012B is
// registered for uWpShellCommon (a base class the game only tests with IsKindOf, VA 0x721BC6 / 0xC4957A; no uWp2b.arc: never made from
// its key) and 0x0143 for uWp43 (parameter line "Empty", referenced by no code). Every other line is the game's: 0x014A / 0x014B ("Empty"
// parameter lines) are loaded by name with the gun emplacements (pushed at VA 0x728431 / 0x7D5B36), and an RE4 Remake knife given there
// crashed the game when equipped (2026-11-18: their class made, not a knife). A new weapon takes one: its item info line ([RVA 0xCEACF0 + 4] + low * 0x48), its weapon parameter line (RVA
// 0xDB5170 + low * 0x140) and its upgrade row (RVA 0xDC05E0 + low * 0x1E8: three header dwords, then power, capacity... - the firepower getter reads 0xDC05EC) are copied from the knife it is based on,
// and a unit class is given to it: the game creates an item's unit through the DTI found by the key (7 << 24 | id << 8) in the class
// hash table (VA 0x7BD7B0 -> 0x6D0690: bucket [VA 0x12386A0 + ((key >> 4) & 0xFFF) * 4], chained by DTI +0x14, key at +0x20), and the
// level loader loads Image\Archive\<the DTI's name> for every item held (VA 0x7D584E). A copy of the base knife's DTI (uWp01: 0x30 bytes)
// with the new key and the base's name makes the item a knife unit loading the knife's archive. These copies live in the process heap
// and stay installed when the trainer is reloaded (a unit made from one never points into a freed DLL); the tables stay as written too.
// Each frame the units of these items (both players' records) wear the weapon's own model (custom_models.cpp: tools/import_melee.py
// makes them, held as RE5's knife is).
#include "common/actors.hpp"
#include "common/features.hpp"
#include "common/game.hpp"
#include "common/i18n.hpp"
#include "common/log.hpp"
#include "common/mem.hpp"

#include <memory>
#include <windows.h>
#include <MinHook.h>

#include <intrin.h>
#include <algorithm>
#include <cstdio>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <iterator>
#include <mutex>
#include <string>

namespace features {
bool GiveItemTo(int playerIndex, uint16_t id, int count);  // inventory.cpp
void* LoadCustomModel(const char* name);                    // custom_models.cpp
void* LoadCustomTexture(const char* name);                  // custom_models.cpp
bool EnsureSetModelHook();                                  // custom_models.cpp
bool SetUnitModel(uintptr_t unit, void* model);             // custom_models.cpp
const char* LocalizedGamePath(const char* path);           // inventory.cpp
void RefreshNewWeaponLabels();                              // inventory.cpp: the lists' names of the shared ids
bool IsNewWeapon(uint16_t id);                              // below
bool IsKnifeItem(uint16_t id);                              // inventory.cpp
int FindUnitEffects(uintptr_t player, uintptr_t parent, uintptr_t* out, int max);  // dual_pistols.cpp
uint16_t PlayerHeldItem(uintptr_t player);                  // knife.cpp
bool LoadWeaponArchive(const char* name);                   // inventory.cpp: Image\Archive\<name>, kept loaded

namespace {
constexpr uintptr_t kInfoTables = 0xCEACF0;    // RVA: per category, the item info lines (0x48 each)
constexpr uintptr_t kParams = 0xDB5170;        // RVA: weapon parameter lines (0x140 each)
constexpr uintptr_t kUpgrades = 0xDC05E0;      // RVA: weapon upgrade rows (0x7A dwords each, from their three header dwords)
constexpr uintptr_t kDtiBuckets = 0x12386A0;   // VA: the class hash table
constexpr uintptr_t kKnifeDti = 0x1203EB8;     // VA: uWp01's DTI (uWpKnife)

struct NewWeapon {
    uint16_t id;        // a free line of the game's tables
    uint16_t base;      // the knife it copies
    uintptr_t dti;      // the base's DTI (VA)
    const char* name;   // its name in the trainer's lists (French source, i18n at display)
    const char* model;  // DataDir\models\<model>.mod (tools/import_melee.py)
    const char* game;   // its name in the game (the inventory's; letters, digits, spaces, ( ) . ' - + &)
    uint32_t message;   // 0: its line's own dummy (12 characters); else two unused dummies merged (24 characters, TickNames)
    bool expendable;    // dropped by the enemies, thrown away once broken (user, 2026-11-18: the kitchen and boot knives only)
    bool shadows;       // the game registers a class for its key but never makes it: ours put in front (see above)
    int variant;        // 0 always; 1 with "Haches de RE9" (g_axes) on, 2 with it off: two weapons on one id
    const char* alt;    // a shared id's weapon built on the other knife's skeleton (tools/import_melee.py <model>_alt): worn by the units
                        // the game made for the id's other weapon (user, 2026-11-18: "the option must handle the knives or axes already
                        // in the inventory, the sheath or the Organiser")
};
constexpr uintptr_t kShevaKnifeDti = 0x120408C;  // VA: uWp0e's DTI (Sheva's knife)
// RE4 Remake's knives (user, 2026-11-18: "the combat knife, the survival, military, boot and kitchen knives"; their English names the
// official ones: Combat Knife wp5000, Fighting Knife wp5001, Primal Knife wp5006, Kitchen Knife wp5002, Boot Knife wp5003) on Sheva's
// knife (its smaller model, its archive uWp0e), each with two merged dummies for its name (up to 24 characters). Five free ids for seven
// weapons (above): the combat, kitchen and boot knives have their own; the fighting and primal knives share the axes' ids (user,
// 2026-11-18: "an option, unticked the knives, ticked the RE9 axes in their place"): "Haches de RE9 à la place..." (g_axes).
constexpr NewWeapon kNew[] = {
    { 0x0118, 0x0101, kKnifeDti, "Hachette de Leon (RE9)", "re9_hatchet", "Hachette", 0, false, false, 1, "re9_hatchet_alt_r2" },
    { 0x0128, 0x0101, kKnifeDti, "Mortal Edge (HUNK, RE9)", "re9_mortal_edge", "Mortal Edge", 0, false, false, 1, "re9_mortal_edge_alt_r2" },
    { 0x0118, 0x010E, kShevaKnifeDti, "Couteau militaire (RE4 Remake)", "re4r_fighting_knife_r3", "Couteau militaire", 156, false, false, 2,
      "re4r_fighting_knife_r3_alt" },
    { 0x0128, 0x010E, kShevaKnifeDti, "Couteau de survie (RE4 Remake)", "re4r_primal_knife_r3", "Couteau de survie", 158, false, false, 2,
      "re4r_primal_knife_r3_alt" },
    { 0x012A, 0x010E, kShevaKnifeDti, "Couteau de combat (Leon, RE4 Remake)", "re4r_combat_knife_r3", "Couteau de combat", 150, false, false, 0,
      nullptr },
    { 0x012B, 0x010E, kShevaKnifeDti, "Couteau de cuisine (RE4 Remake)", "re4r_kitchen_knife_r3", "Couteau de cuisine", 152, true, true, 0,
      nullptr },
    { 0x0143, 0x010E, kShevaKnifeDti, "Couteau de botte (RE4 Remake)", "re4r_boot_knife_r3", "Couteau de botte", 154, true, true, 0, nullptr },
};
std::atomic<bool> g_axes{ false };  // "Haches de RE9 à la place des couteaux militaire et de survie"
bool Active(const NewWeapon& w) { return w.variant == 0 || (w.variant == 1) == g_axes.load(std::memory_order_relaxed); }

// The active weapon of an id (its index in kNew), -1 none.
int ActiveOf(uint16_t id) {
    for (size_t k = 0; k < std::size(kNew); ++k)
        if (kNew[k].id == id && Active(kNew[k])) return static_cast<int>(k);
    return -1;
}
// The game's own lines an earlier build named (2026-11-18 morning: 0x014A / 0x014B taken for knives by mistake): their message given back.
struct NameUndo {
    uint16_t id;
    uint32_t ours;
    uint32_t original;
};
constexpr NameUndo kNameUndo[] = { { 0x014A, 156, 75 }, { 0x014B, 158, 76 } };

uint32_t KeyOf(uint16_t id) { return 0x07000000u | (static_cast<uint32_t>(id) << 8); }

// A DTI of the trainer's (a heap copy), not one of the game's (in its image).
// Outside the exe's image (2026-11-19 night: "+ 0x2000000" took in the process heap's low blocks - an earlier instance's DTI there read as
// "the game's", Install failed and logged every frame, 87 000 lines: the game stuttered).
bool OurDti(uintptr_t node) {
    static const uintptr_t size = [] {
        const uint8_t* base = mem::Rva(0);
        const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
        return static_cast<uintptr_t>(reinterpret_cast<const IMAGE_NT_HEADERS32*>(base + dos->e_lfanew)->OptionalHeader.SizeOfImage);
    }();
    const uintptr_t image = reinterpret_cast<uintptr_t>(mem::Rva(0));
    return node && (node < image || node >= image + size);
}

uintptr_t FindDti(uint32_t key) {
    uintptr_t node = 0;
    mem::Read(kDtiBuckets + ((key >> 4) & 0xFFF) * 4, node);
    for (int guard = 0; node && guard < 256; ++guard) {
        uint32_t k = 0;
        if (mem::Read(node + 0x20, k) && k == key) return node;
        if (!mem::Read(node + 0x14, node)) return 0;
    }
    return 0;
}

bool Copy(uintptr_t to, uintptr_t from, size_t size) {
    uint8_t buf[0x200];
    if (size > sizeof(buf) || !mem::SafeRead(reinterpret_cast<void*>(from), buf, size)) return false;
    return mem::SafeWrite(reinterpret_cast<void*>(to), buf, size) || mem::WriteCode(reinterpret_cast<void*>(to), buf, size);
}

// Every new weapon is held as Chris's knife (user, 2026-11-18: "the RE4 knives are upside down in Chris's hand, and offset"): its info
// line's equip index (+0x3C) indexes the hand offsets (sParameter ITEM_EQUIP_OFS_INFO_STRUCT, RVA 0xDB28B0, inventory.cpp): Sheva's knife's
// (0xC) is made for her LEFT hand (she is left-handed: zero there, (-13.63, -0.4, 1.31) for a man's right hand), Chris's (1) for a man's
// right hand (zero; a woman's left hand gets (0, -4, 1) and a half turn). The imported models are in Chris's knife's frame (the right
// hand's: tools/import_melee.py), whatever knife's class and skeleton carry them.
bool HeldAsChrisKnife(uintptr_t infoTable, unsigned to) {
    uint32_t equip = 0, now = 0;
    if (!mem::Read(infoTable + 0x01 * 0x48 + 0x3C, equip) || !mem::Read(infoTable + to * 0x48 + 0x3C, now)) return false;
    return now == equip || mem::Write(infoTable + to * 0x48 + 0x3C, equip);
}

bool Install(const NewWeapon& w) {
    const uint32_t key = KeyOf(w.id);
    uintptr_t infoTable = 0;
    if (!mem::Read(reinterpret_cast<uintptr_t>(mem::Rva(kInfoTables)) + 4 * (w.id >> 8), infoTable) || !infoTable) return false;
    const unsigned to = w.id & 0xFF, from = w.base & 0xFF;
    // The line's own message index (+0x40), its name (TickNames): low + 1 on every free line (0x0118 0x19, 0x0128 0x29, 0x014B 0x4C).
    const uint32_t nameIndex = to + 1;
    const uintptr_t found = FindDti(key);
    uintptr_t foundName = 0, baseName = 0;
    const bool sameBase = found && mem::Read(found + 4, foundName) && mem::Read(w.dti + 4, baseName) && foundName == baseName;
    if (found && OurDti(found) && sameBase) {
        // Installed by an earlier instance of the trainer (its name's message kept when TickNames gave it one).
        HeldAsChrisKnife(infoTable, to);
        uint32_t now = 0;
        if (w.message && mem::Read(infoTable + to * 0x48 + 0x40, now) && now == w.message) return true;
        return mem::Write(infoTable + to * 0x48 + 0x40, nameIndex);
    }
    // Ours on another base: the id's other weapon (g_axes changed), made again below (its new DTI in front of the old one).
    if (found && !OurDti(found) && !w.shadows) {  // the game's class: never a knife there
        static uint64_t told = 0;  // once per id
        if (!(told & (1ull << (w.id & 0x3F))))
            LOG("new weapons: %04X is the game's (a class of its own, DTI %08X): not installed", w.id, static_cast<unsigned>(found));
        told |= 1ull << (w.id & 0x3F);
        return false;
    }
    const bool tables = Copy(infoTable + to * 0x48, infoTable + from * 0x48, 0x48) && mem::Write(infoTable + to * 0x48 + 0x40, nameIndex) &&
                        Copy(reinterpret_cast<uintptr_t>(mem::Rva(kParams)) + to * 0x140, reinterpret_cast<uintptr_t>(mem::Rva(kParams)) + from * 0x140,
                             0x140) &&
                        Copy(reinterpret_cast<uintptr_t>(mem::Rva(kUpgrades)) + to * 0x1E8,
                             reinterpret_cast<uintptr_t>(mem::Rva(kUpgrades)) + from * 0x1E8, 0x1E8);
    if (!tables) {
        LOG("new weapons: %04X's tables not written", w.id);
        return false;
    }
    HeldAsChrisKnife(infoTable, to);
    // The DTI: the base's, the new key, chained at its bucket's head (one pointer write publishes it).
    auto* dti = static_cast<uint8_t*>(HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, 0x40));
    if (!dti || !mem::SafeRead(reinterpret_cast<void*>(w.dti), dti, 0x30)) return false;
    std::memcpy(dti + 0x20, &key, 4);
    const uintptr_t bucket = kDtiBuckets + ((key >> 4) & 0xFFF) * 4;
    uintptr_t head = 0;
    mem::Read(bucket, head);
    std::memcpy(dti + 0x14, &head, 4);
    MemoryBarrier();
    const uintptr_t node = reinterpret_cast<uintptr_t>(dti);
    if (!mem::Write(bucket, node) && !mem::WriteCode(reinterpret_cast<void*>(bucket), &node, sizeof(node))) return false;
    LOG("new weapons: %04X (%s) made a %04X knife: DTI %08X key %08X%s", w.id, w.name, w.base, static_cast<unsigned>(node), key,
        w.shadows ? " (in front of the game's unused class)" : "");
    return true;
}

bool g_installed = false;
// The unload begun (user, 2026-11-19, the game froze at a hot reload: the game thread's tick dressed an axe with its model just released by
// custom_models.cpp's restore - "dressed on the game thread (FAULT)" after "overlay shut down"): nothing dressed nor installed any more.
std::atomic<bool> g_unloading{ false };

// ---- Names. The item names are the strings of etc\message\mes_item_<language> (an rMessage, DTI RVA 0xDE9328: +0x60 its string
// pointer table, +0x64 its MSG2 data), the one an item info line's +0x40 indexes (Chris's knife: 2, "Couteau"). Each string: (0, 0x401),
// then a pair (glyph * 2, width) a character, then (0, 0x42C); the table points at its first character; the glyphs' widths are read from
// the file itself (tools/re5_messages.py's glyph table).
// A heap string froze the inventory on opening (2026-11-18 08:48): its pointer outside the file's MSG2 data. So a name is written IN PLACE
// over unused dummy strings ("(dummy_wpXX)", 12 characters) in the loaded file's data. The game draws a string up to the next one's
// (0, 0x401) (an early (0, 0x42C) was drawn over: "Hachette18)", user 2026-11-18) - the name, then spaces of no width up to that.
// Longer names (the RE4 Remake knives': "Couteau de cuisine" is 18 characters) take two neighbouring unused dummies i, i + 1 as one: 24
// characters, (0, 0x42C), (0, 0x401), then i + 1 left empty, its table entry moved to its own (0, 0x42C) just before i + 2's (0, 0x401) -
// right too if the game sized a string by the next entry. Unused: the weapon lines 0x00-0x8F (category 1 ends where category 2's table
// begins) use messages 1-144; 145-199 are "(dummy_wp90)" .. "(dummy_wpc7)". The rMessage is the game's own (sResource::Load returns the
// loaded one); written again if the game reloads it.
constexpr bool kNamesOn = true;
void* g_messages = nullptr;  // render thread: the item names' rMessage, held by the trainer
// The names in the GAME's language (2026-11-18: written in the trainer's, English, into a French game): its file's suffix (mes_item_f
// French, _e English, _s Spanish; the others English).
i18n::Lang g_gameLang = i18n::Lang::En;
struct NameString {
    uint32_t index;   // its message (0: not measured yet)
    uint32_t length;  // its characters (the room for the name)
    bool refused;     // not dummies there: left alone
};
NameString g_names[32]{};  // kNew's, then kRenames'

// RE5's own knives renamed (user, 2026-11-18: "they are all called Couteau: Machette (Chris's knife), Couteau BSAA (Chris's variant),
// Couteau (Sheva's knife), the Sheva variant I don't know the name"). Each has its own message (2, 36, 37; Sheva's 15), only 7
// characters long ("Couteau"): a renamed knife's line (+0x40) points at two merged dummies (190-195) holding its name. The line's own
// message is given back at the unload.
struct Rename {
    uint16_t id;
    uint32_t original;  // the game's message for the line
    uint32_t message;   // the first of its two merged dummies
    const char* game;   // its new name (at most 24 characters)
};
constexpr Rename kRenames[] = {
    { 0x0101, 2, 190, "Machette" },
    { 0x0123, 36, 192, "Couteau BSAA" },
    { 0x0124, 37, 194, "Poignard" },
};
bool g_renamed = false;

struct NameTarget {
    uint16_t id;
    uint32_t own;      // the line's message before the trainer (a new weapon's: its line's own dummy, low + 1)
    uint32_t message;  // where its name goes (own: in place; else two merged dummies)
    const char* text;
    bool restore;      // given back at the unload (RE5's own knives)
};

size_t NameTargets(NameTarget (&out)[32]) {
    size_t n = 0;
    for (const NewWeapon& w : kNew)
        if (Active(w)) out[n++] = { w.id, (w.id & 0xFFu) + 1, w.message ? w.message : (w.id & 0xFFu) + 1, w.game, false };
    for (const Rename& r : kRenames) out[n++] = { r.id, r.original, r.message, r.game, true };
    return n;
}

uintptr_t InfoLine(uint16_t id) {
    uintptr_t infoTable = 0;
    if (!mem::Read(reinterpret_cast<uintptr_t>(mem::Rva(kInfoTables)) + 4 * (id >> 8), infoTable) || !infoTable) return 0;
    return infoTable + (id & 0xFF) * 0x48;
}

// A line on its name's message (after the name is written: never a frame showing the dummy).
void PointLine(const NameTarget& t) {
    const uintptr_t line = InfoLine(t.id);
    uint32_t now = 0;
    if (!line || !mem::Read(line + 0x40, now) || now == t.message) return;
    if (now != t.own) {  // not the game's own line any more: leave it
        static uint32_t logged = 0;
        if (logged != (t.id | (now << 16))) LOG("new weapons: %04X's message is %u (expected %u): not renamed", t.id, now, t.own);
        logged = t.id | (now << 16);
        return;
    }
    if (mem::Write(line + 0x40, t.message) && t.restore) g_renamed = true;
}

void RestoreRenames() {
    if (!g_renamed) return;
    for (const Rename& r : kRenames) {
        const uintptr_t line = InfoLine(r.id);
        uint32_t now = 0;
        if (line && mem::Read(line + 0x40, now) && now == r.message) mem::Write(line + 0x40, r.original);
    }
    g_renamed = false;
}

int GlyphOf(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'Z') return 28 + (c - 'A');
    if (c >= 'a' && c <= 'z') return 54 + (c - 'a');
    switch (c) {
    case '(': return 12;
    case ')': return 13;
    case ' ': return 14;
    case '&': return 15;
    case '.': return 19;
    case '\'': return 21;
    case '-': return 23;
    case '+': return 24;
    default: return 14;
    }
}

void TickNames() {
    static DWORD last = 0;
    if (!g_installed || GetTickCount() - last < 1000) return;
    last = GetTickCount();
    if (!g_messages) {
        const char* path = LocalizedGamePath("etc\\message\\mes_item");
        void* mgr = nullptr;
        if (!path || !mem::Read(reinterpret_cast<uintptr_t>(mem::Rva(0xE34580)), mgr) || !mgr) return;
        using ResLoadFn = void*(__fastcall*)(void* mgr, void* edx, void* type, const char* path, unsigned flags);
        void* res = nullptr;
        __try {
            res = reinterpret_cast<ResLoadFn>(mem::Rva(0x48B70))(mgr, nullptr, mem::Rva(0xDE9328), path, 1);
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            res = nullptr;
        }
        if (!res) return;
        g_messages = res;
        const char* suffix = std::strrchr(path, '_');
        g_gameLang = suffix && suffix[1] == 'f' ? i18n::Lang::Fr : suffix && suffix[1] == 's' ? i18n::Lang::Es : i18n::Lang::En;
        LOG("new weapons: names in %s (%p), %s", path, res, i18n::Name(g_gameLang));
    }
    uintptr_t table = 0, data = 0;
    const uintptr_t msg = reinterpret_cast<uintptr_t>(g_messages);
    if (!mem::Read(msg + 0x60, table) || !table || !mem::Read(msg + 0x64, data) || !data) return;
    const uint32_t count = 600;  // the widths from the first strings (the MSG2 header holds no count here); the item names are all below
    // The widths of the glyphs (every string of the file).
    uint16_t width[256] = {};
    for (uint32_t i = 0; i < count; ++i) {
        uintptr_t at = 0;
        if (!mem::Read(table + 4 * i, at) || !at) continue;
        for (int c = 0; c < 128; ++c) {
            uint16_t pair[2];
            if (!mem::SafeRead(reinterpret_cast<void*>(at + 4 * c), pair, sizeof(pair)) || (pair[0] == 0 && pair[1] >= 0x400)) break;
            if (pair[0] / 2 < 256 && !width[pair[0] / 2]) width[pair[0] / 2] = pair[1];
        }
    }
    for (const NameUndo& u : kNameUndo) {
        const uintptr_t line = InfoLine(u.id);
        uint32_t now = 0;
        if (line && mem::Read(line + 0x40, now) && now == u.ours && mem::Write(line + 0x40, u.original))
            LOG("new weapons: the game's line %04X's message given back (%u)", u.id, u.original);
    }
    NameTarget targets[32];
    const size_t total = NameTargets(targets);
    for (size_t k = 0; k < total; ++k) {
        const NameTarget& t = targets[k];
        const bool merged = t.message != t.own;
        const uint32_t index = t.message;
        NameString& n = g_names[k];
        if (n.index && n.index != index) n = {};  // another weapon there now (g_axes changed)
        if (n.refused || index + 2 >= count) continue;
        uintptr_t at = 0, next = 0, after = 0;  // the string's first character (its (0, 0x401) just before), the next two's
        if (!mem::Read(table + 4 * index, at) || !at || at < data || !mem::Read(table + 4 * (index + 1), next) ||
            !mem::Read(table + 4 * (index + 2), after))
            continue;
        if (!n.index) {
            if (merged) {
                // Two strings of 12 characters (the dummies'; maybe already named by an earlier instance), or already merged (i + 1's entry at
                // its own (0, 0x42C)).
                if (after <= at + 16 || after - at > 4 * 62 || !((next - at == 56 && after - next == 56) || next == after - 8)) {
                    n.refused = true;
                    LOG("new weapons: messages %u-%u are not two unused dummies: %04X not named", index, index + 1, t.id);
                    continue;
                }
                n.length = static_cast<uint32_t>((after - at) / 4 - 4);
            } else {
                if (next <= at + 8 || next - at > 4 * 66) continue;
                n.length = static_cast<uint32_t>((next - at) / 4 - 2);
            }
            n.index = index;
        }
        const char* text = i18n::TrIn(g_gameLang, t.text);
        const size_t len = std::min<size_t>(std::strlen(text), n.length);
        uint16_t want[2 * 64] = {};
        for (size_t c = 0; c < n.length; ++c) {
            const int g = c < len ? GlyphOf(text[c]) : GlyphOf(' ');
            want[2 * c] = static_cast<uint16_t>(g * 2);
            want[2 * c + 1] = c < len ? (width[g] ? width[g] : 0x3D) : 0;
        }
        size_t pairs = n.length;
        if (merged) {  // the end, then the emptied second dummy's start (its own end and i + 2's start are the game's)
            want[2 * pairs] = 0, want[2 * pairs + 1] = 0x42C, ++pairs;
            want[2 * pairs] = 0, want[2 * pairs + 1] = 0x401, ++pairs;
        }
        const size_t bytes = 2 * pairs * sizeof(uint16_t);
        uint16_t now[2 * 64] = {};
        if (mem::SafeRead(reinterpret_cast<void*>(at), now, bytes) && std::memcmp(now, want, bytes) != 0 &&
            mem::SafeWrite(reinterpret_cast<void*>(at), want, bytes))
            LOG("new weapons: %04X named \"%.*s\" in place of %s (message %u, %u characters there)", t.id, static_cast<int>(len), text,
                merged ? "two dummies" : "its dummy", index, n.length);
        if (merged) {
            const uintptr_t emptied = at + 4 * n.length + 8;
            if (next != emptied && !mem::Write(table + 4 * (index + 1), emptied)) continue;
        }
        PointLine(t);
    }
}

// The item icons (the inventory grid VA 0xA73D74, the HUD and two more callers): VA 0x9F1CB0 (thiscall(id), ret 4) finds the id in the
// table at VA 0x1122D10 (id, icon index; 0 ends it) and returns [this + index * 4 + 0x12D0]: nothing for a new id, an empty cell. A new
// weapon asks for its base knife's icon.
using IconFn = void*(__fastcall*)(void* self, void* edx, uint32_t id);
IconFn g_icon = nullptr;
bool g_iconHooked = false;

// Each new weapon's icon (tools/import_melee.py: DataDir\models\icon_<model>.tex, 128 x 128): a copy of its base knife's GUI element
// (+0x24..+0x30 its rectangle in its texture's pixels, +0x48 the texture; the cell copies both) with its own texture and the whole of
// it. Made once the texture is loaded (TickModels, render thread); the base's icon until then.
std::atomic<void*> g_iconTexture[16]{};
std::atomic<uint8_t*> g_iconElement[16]{};  // heap, never freed (GUI cells may hold on)
constexpr size_t kElementSize = 0x80;

// The callers given the copy, by their return address: each only reads the element's +0x14..+0x30 and +0x48 (its rectangle, its texture
// handed to the cell's setTexture VA 0xCD5F70, which takes its own reference). The inventory grid (VA 0xA73D74), VA 0x9F1DBF and VA
// 0x765F3F (also +0x14..+0x20, scaled). Not VA 0x9F821B: it copies the rectangle alone onto an element keeping the atlas texture.
// (2026-11-18: the copy given to every caller was blamed for a freeze moving the hatchet into a cell; the setModel call from the render
// thread was the likelier cause - without it, no freeze any more.)
constexpr uintptr_t kIconCallers[] = { 0xA73D79, 0x9F1DC4, 0x765F44 };

void* __fastcall HookIcon(void* self, void* edx, uint32_t id) {
    for (size_t k = 0; k < std::size(kNew); ++k) {
        const NewWeapon& w = kNew[k];
        if (w.id != (id & 0xFFFF) || !Active(w)) continue;
        void* const base = g_icon(self, edx, w.base);
        void* const texture = g_iconTexture[k].load(std::memory_order_acquire);
        const uintptr_t caller = reinterpret_cast<uintptr_t>(_ReturnAddress());
        bool copies = false;
        for (uintptr_t c : kIconCallers) copies |= caller == c;
        if (!copies || !base || !texture) return base;
        uint8_t* element = g_iconElement[k].load(std::memory_order_acquire);
        if (!element) {
            auto* e = static_cast<uint8_t*>(HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, kElementSize));
            if (!e || !mem::SafeRead(base, e, kElementSize)) {
                if (e) HeapFree(GetProcessHeap(), 0, e);
                return base;
            }
            const int32_t rect[4] = { 0, 0, 128, 128 };  // x0, y0, x1, y1 in its texture's pixels: the whole icon
            std::memcpy(e + 0x24, rect, sizeof(rect));
            std::memcpy(e + 0x48, &texture, 4);
            uint8_t* expected = nullptr;
            if (g_iconElement[k].compare_exchange_strong(expected, e)) {
                element = e;
                LOG("new weapons: %04X's icon element %p (texture %p), first asked from %08X", w.id, e, texture, static_cast<unsigned>(caller));
            } else {
                HeapFree(GetProcessHeap(), 0, e);
                element = expected;
            }
        }
        return element;
    }
    return g_icon(self, edx, id);
}

bool EnsureIconHook() {
    if (g_iconHooked) return true;
    uint8_t* const target = mem::Rva(0x5F1CB0);
    const uint8_t expected[] = { 0xA1, 0x10, 0x2D, 0x12, 0x01, 0x85, 0xC0 };
    if (!mem::IsGameCode(target, sizeof(expected)) || std::memcmp(target, expected, sizeof(expected)) != 0) {
        LOG("new weapons: icon lookup: unexpected bytes %s", mem::Hex(target, sizeof(expected)).c_str());
        return false;
    }
    MH_STATUS st = MH_CreateHook(target, reinterpret_cast<void*>(&HookIcon), reinterpret_cast<void**>(&g_icon));
    if (st != MH_OK && st != MH_ERROR_ALREADY_CREATED) return false;
    st = MH_EnableHook(target);
    g_iconHooked = st == MH_OK || st == MH_ERROR_ENABLED;
    LOG("new weapons: icon lookup hook %s", g_iconHooked ? "installed" : "FAILED");
    return g_iconHooked;
}

// The table's other readers (user, 2026-11-29: "RE5's knives show in the Organiser, RE4 Remake's show as an M92F", RE9's axes too): three
// functions look the id up inline in the table at VA 0x1122D10 - (id, icon index) pairs, id 0 ending it; VA 0x9F8470 / 0x9F86D0 / 0x9F8C60,
// the Organiser's cells among them - and for an id they do not find leave the cell's last icon. A copy of the table with the new weapons'
// ids (their base knife's icon index) given to them: their two references each to the table (mov ecx, [table]; mov eax, table) made ours.
// The base's icon there (the cell keeps the atlas texture: the rectangle alone is copied), not the weapon's own.
constexpr uintptr_t kIconTable = 0x1122D10;  // VA
constexpr uintptr_t kIconTableRefs[] = { 0x9F847E, 0x9F8485, 0x9F86DE, 0x9F86E5, 0x9F8C71, 0x9F8C78 };  // VA of each reference's address
uint32_t* g_iconTable = nullptr;  // heap, never freed (the code may read it until its patches are restored)
size_t g_iconTableCount = 0;      // its pairs, the end's included
std::vector<std::unique_ptr<mem::Patch>> g_iconTablePatches;

// The new weapons' pairs in our copy: each active weapon's id with its base's icon index (again when "Haches de RE9..." changed).
void FillIconTable() {
    if (!g_iconTable) return;
    for (size_t k = 0; k < std::size(kNew); ++k) {
        const NewWeapon& w = kNew[k];
        if (!Active(w)) continue;
        uint32_t index = 0;
        bool found = false;
        for (size_t i = 0; i + 1 < g_iconTableCount && g_iconTable[2 * i]; ++i)
            if (g_iconTable[2 * i] == w.base) {
                index = g_iconTable[2 * i + 1];
                found = true;
            }
        for (size_t i = 0; found && i + 1 < g_iconTableCount && g_iconTable[2 * i]; ++i)
            if (g_iconTable[2 * i] == w.id) g_iconTable[2 * i + 1] = index;
    }
}

bool EnsureIconTable() {
    if (!g_iconTablePatches.empty()) return true;
    std::vector<uint32_t> pairs;
    for (int i = 0; i < 1024; ++i) {
        uint32_t id = 0, index = 0;
        if (!mem::Read(kIconTable + 8 * i, id) || !mem::Read(kIconTable + 8 * i + 4, index)) return false;
        if (!id) break;
        pairs.push_back(id);
        pairs.push_back(index);
    }
    if (pairs.empty()) return false;
    for (const NewWeapon& w : kNew) {  // each id once (the shared ids' two weapons)
        bool present = false;
        for (size_t i = 0; i < pairs.size(); i += 2) present = present || pairs[i] == w.id;
        if (!present) {
            pairs.push_back(w.id);
            pairs.push_back(0);
        }
    }
    pairs.push_back(0);
    pairs.push_back(0);
    if (!g_iconTable) {
        g_iconTable = static_cast<uint32_t*>(HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, pairs.size() * 4 + 64));
        if (!g_iconTable) return false;
    }
    std::memcpy(g_iconTable, pairs.data(), pairs.size() * 4);
    g_iconTableCount = pairs.size() / 2;
    FillIconTable();
    const uint32_t ours = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(g_iconTable));
    std::vector<uint8_t> original(4), patched(4);
    const uint32_t theirs = static_cast<uint32_t>(kIconTable);
    std::memcpy(original.data(), &theirs, 4);
    std::memcpy(patched.data(), &ours, 4);
    for (const uintptr_t va : kIconTableRefs) {
        auto patch = std::make_unique<mem::Patch>("new weapons: icon table", va - 0x400000, original, patched);
        if (!patch->Apply()) {
            LOG("new weapons: the icon table's reference at %08X not made ours", static_cast<unsigned>(va));
            for (auto& made : g_iconTablePatches) made->Restore();
            g_iconTablePatches.clear();
            return false;
        }
        g_iconTablePatches.push_back(std::move(patch));
    }
    LOG("new weapons: the item icon table copied with the new ids (%u pairs) for its %u inline readers", static_cast<unsigned>(g_iconTableCount),
        static_cast<unsigned>(std::size(kIconTableRefs) / 2));
    return true;
}

// Render thread: the models and icons loaded (resources), ready for the game thread's dressing (NewWeaponModelFor, NewWeaponsGameTick).
std::atomic<void*> g_model[16]{};
std::atomic<void*> g_altModel[16]{};  // the same weapon on the other knife's skeleton (NewWeapon::alt)

void TickModels() {
    if (!g_installed || !actors::InGame()) return;
    for (size_t k = 0; k < std::size(kNew); ++k) {
        if (!kNew[k].model || !Active(kNew[k])) continue;
        if (!g_model[k].load(std::memory_order_relaxed))
            if (void* model = LoadCustomModel(kNew[k].model)) g_model[k].store(model, std::memory_order_release);
        if (kNew[k].alt && !g_altModel[k].load(std::memory_order_relaxed))
            if (void* model = LoadCustomModel(kNew[k].alt)) g_altModel[k].store(model, std::memory_order_release);
        if (!g_iconTexture[k].load(std::memory_order_relaxed)) {
            const std::string icon = std::string("icon_") + kNew[k].model;
            if (void* texture = LoadCustomTexture(icon.c_str())) g_iconTexture[k].store(texture, std::memory_order_release);
        }
    }
}

// The knife units (uWp01's class, vtable RVA 0xC30668; uWp0e's, Sheva's knife, RVA 0xC30A18) of a new weapon: one lying (its item id at +0x1AF6) or in a player's record.
// The id's active weapon (g_axes).
int NewWeaponOfUnit(uintptr_t unit) {
    uintptr_t vtable = 0;
    if (!unit || !mem::Read(unit, vtable) ||
        (vtable != reinterpret_cast<uintptr_t>(mem::Rva(0xC30668)) && vtable != reinterpret_cast<uintptr_t>(mem::Rva(0xC30A18))))
        return -1;
    uint16_t lying = 0;
    if (mem::Read(unit + 0x1AF6, lying))
        if (const int k = ActiveOf(lying); k >= 0) return k;
    for (int i = 0; i < 2; ++i) {
        const uintptr_t player = actors::Player(i);
        if (!player) continue;
        for (int r = 0; r < 24; ++r) {
            const uintptr_t record = player + 0x21A0 + 4 + 0x30 * r;
            uint8_t inUse = 0;
            uint32_t id = 0;
            uintptr_t u = 0;
            if (!mem::Read(record + 0x2C, u) || u != unit || !mem::Read(record + 0x29, inUse) || !inUse || !mem::Read(record + 4, id)) continue;
            if (const int k = ActiveOf(static_cast<uint16_t>(id & 0xFFFF)); k >= 0) return k;
        }
    }
    return -1;
}

bool g_installedAxes = false;  // the g_axes the shared ids were installed with

bool InstallAll() {
    if (g_installed) return true;
    if (!game::IsSupported()) return false;
    bool ok = EnsureIconHook() && EnsureSetModelHook();
    if (!EnsureIconTable()) LOG("new weapons: the Organiser's icons keep the base game's table");
    g_installedAxes = g_axes.load();
    for (const NewWeapon& w : kNew)
        if (Active(w)) ok = Install(w) && ok;
    g_installed = ok;
    return ok;
}

// "Haches de RE9..." changed: the shared ids made again as the other weapon (their lines from its base, a DTI of its base's class).
void SyncVariants() {
    if (!g_installed || g_axes.load() == g_installedAxes) return;
    g_installedAxes = g_axes.load();
    for (const NewWeapon& w : kNew)
        if (w.variant && Active(w)) Install(w);
    for (NameString& n : g_names) n = {};
    FillIconTable();  // the shared ids' icons: their new base's
    LOG("new weapons: ids 0118 / 0128 are now %s", g_installedAxes ? "RE9's axes" : "RE4 Remake's fighting and primal knives");
}

// ---- Knife motions by the holder's sex (user, 2026-11-18: "the RE4 knives being on Sheva's knife give Chris Sheva's animations, he walks a
// little girly; that he strikes with the knife's animations is good, but out of the aim the animations should stay the character's; the same
// problem equipping Sheva's two knives on Chris"). A weapon unit keeps a list for a man (+0xA8C, pl00wpXX) and one for a woman (+0xA90,
// pl01wpXX) and Player::SetWeaponMotion (RVA 0x75A7A0) puts the holder's in his bank 5 (P+0x1AF8 the sex); Sheva's knife's archive uWp0e
// and Jill's uWp24 hold only pl01wp0e / pl01wp24 (both fields point at it, read live), Chris's uWp01 / Wesker's uWp23 only pl00wp01 /
// pl00wp23. Every weapon list has the same slots (MODLOG): 0x00-0x0D the idle, walks, runs, turns and side steps, 0x14-0x47 the aim, its
// begin / end, the strikes and their blends, 0x6E / 0x73 hand poses. A knife unit of the players whose list for its holder's sex is the
// other sex's gets a list made of both: the slots 0x14-0x47 the knife's, every other the holder's own knife's (pl00wp01 for a man, pl01wp0e
// for a woman). Made like re6_motions.cpp's re6_melee resource (rMotionList vtable RVA 0xCB6114: its path at +4, references +0x44 kept high
// - never released -, size +0x50, data +0x60 = the LMT v51 with its offsets turned into addresses): only the table is new, its pointers go
// into the two loaded lists (held by the trainer).
constexpr uintptr_t kMotionListVtable = 0xCB6114;  // RVA
constexpr uint32_t kAimFirst = 0x14, kAimEnd = 0x48;
struct Hybrid {
    uintptr_t from;  // the knife's list
    bool female;     // the holder's sex
    void* object;
};
Hybrid g_hybrids[16]{};  // game thread
size_t g_hybridCount = 0;
void* g_ownKnifeList[2] = {};  // the characters' own knife lists: pl00wp01, pl01wp0e

void* LoadMotionList(const char* archive, const char* path) {
    void* mgr = nullptr;
    if (!LoadWeaponArchive(archive) || !mem::Read(reinterpret_cast<uintptr_t>(mem::Rva(0xE34580)), mgr) || !mgr) return nullptr;
    using ResLoadFn = void*(__fastcall*)(void* mgr, void* edx, void* type, const char* path, unsigned flags);
    void* res = nullptr;
    __try {
        res = reinterpret_cast<ResLoadFn>(mem::Rva(0x48B70))(mgr, nullptr, mem::Rva(0xE4B574), path, 1);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        res = nullptr;
    }
    uintptr_t vtable = 0;
    uint32_t state = 0;
    if (!res || !mem::Read(reinterpret_cast<uintptr_t>(res), vtable) || vtable != reinterpret_cast<uintptr_t>(mem::Rva(kMotionListVtable)) ||
        !mem::Read(reinterpret_cast<uintptr_t>(res) + 0x4C, state) || !(state & 1)) {
        LOG("knife motions: %s not available (%p, state %08X)", path, res, state);
        return nullptr;
    }
    return res;
}

// An rMotionList's LMT v51 data and slot count.
bool ListData(uintptr_t object, uintptr_t& data, uint16_t& count) {
    uintptr_t vtable = 0;
    uint8_t header[8]{};
    if (!object || !mem::Read(object, vtable) || vtable != reinterpret_cast<uintptr_t>(mem::Rva(kMotionListVtable)) ||
        !mem::Read(object + 0x60, data) || !data || !mem::SafeRead(reinterpret_cast<void*>(data), header, sizeof(header)) ||
        std::memcmp(header, "LMT\0", 4) != 0 || header[4] != 51)
        return false;
    std::memcpy(&count, header + 6, 2);
    return count > 0 && count < 0x400;
}

void* HybridList(uintptr_t from, bool female) {
    for (size_t k = 0; k < g_hybridCount; ++k)
        if (g_hybrids[k].from == from && g_hybrids[k].female == female) return g_hybrids[k].object;
    if (g_hybridCount >= std::size(g_hybrids)) return nullptr;
    void*& own = g_ownKnifeList[female ? 1 : 0];
    if (!own) own = female ? LoadMotionList("uWp0e", "pawn\\pl\\pl01\\motion\\pl01wp0e") : LoadMotionList("uWp01", "pawn\\pl\\pl00\\motion\\pl00wp01");
    uintptr_t knifeData = 0, ownData = 0;
    uint16_t knifeCount = 0, ownCount = 0;
    if (!own || !ListData(from, knifeData, knifeCount) || !ListData(reinterpret_cast<uintptr_t>(own), ownData, ownCount)) return nullptr;
    const uint16_t count = std::max(knifeCount, ownCount);
    const size_t bytes = 8 + 4 * static_cast<size_t>(count);
    auto* table = static_cast<uint8_t*>(VirtualAlloc(nullptr, bytes, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
    auto* object = static_cast<uint8_t*>(VirtualAlloc(nullptr, 0x100, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
    if (!table || !object || !mem::SafeRead(reinterpret_cast<void*>(knifeData), table, 8) ||
        !mem::SafeRead(reinterpret_cast<void*>(from), object, 0x68)) {
        if (table) VirtualFree(table, 0, MEM_RELEASE);
        if (object) VirtualFree(object, 0, MEM_RELEASE);
        return nullptr;
    }
    std::memcpy(table + 6, &count, 2);
    for (uint32_t slot = 0; slot < count; ++slot) {
        const bool aim = slot >= kAimFirst && slot < kAimEnd;
        const uintptr_t data = aim ? knifeData : ownData;
        uint32_t entry = 0;
        if (slot < (aim ? knifeCount : ownCount)) mem::Read(data + 8 + 4 * slot, entry);
        std::memcpy(table + 8 + 4 * slot, &entry, 4);
    }
    char path[0x40]{};
    std::snprintf(path, sizeof(path), "trainer\\knife_%s_%08X", female ? "f" : "m", static_cast<unsigned>(from));
    std::memcpy(object + 4, path, sizeof(path));
    const uint32_t refs = 0x100000, size = static_cast<uint32_t>(bytes), dataAt = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(table));
    std::memcpy(object + 0x44, &refs, 4);
    std::memcpy(object + 0x50, &size, 4);
    std::memcpy(object + 0x60, &dataAt, 4);
    g_hybrids[g_hybridCount++] = { from, female, object };
    char fromPath[0x40]{};
    mem::SafeRead(reinterpret_cast<void*>(from + 4), fromPath, sizeof(fromPath) - 1);
    LOG("knife motions: %s's list for a %s made (%u slots: 0x%X-0x%X the knife's, the rest the character's own knife's)", fromPath,
        female ? "woman" : "man", count, kAimFirst, kAimEnd - 1);
    return object;
}

// ---- No blade blood on the imported weapons (user, 2026-11-18: "the boot and kitchen knives are too short, the blood sticks out of
// them: take it off them as for the axes", then every imported weapon). A blade's blood is a uBioEffect (vtable RVA 0xB6C268) of the knife's own effect list
// (effect\efl\wp\wp0e\wp0e00 for Sheva's knife, +0x190) with the knife unit as its parent (+0x18), drawing the RE5 knife's blood model
// (effect\mod\004d\md004d: that knife's shape) - made at a hit, kept a while, pooled (dual_pistols.cpp). Found a little after a hit by one
// of these weapons (knife.cpp's hit hook: NoteKnifeHitForBlood) and every 3 s while one is in hand, in the units' allocation
// (dual_pistols.cpp FindUnitEffects), and hidden while its parent is one of them: its drawn bit (flags +5 bit 0x08, as player.cpp hides
// player 2) cleared each frame on the game thread (NewWeaponsGameTick); set back once the effect is somewhere else (reused) or at the unload.
// Every imported weapon (user, 2026-11-18: first the short blades and the axes; then, the blood of the long RE4 Remake knives seen where
// Sheva's knife's blade would be - "upside down, at the forearm", the effect drawn from her knife's hold while theirs are held as Chris's
// knife - "take it off every imported weapon").
bool Bloodless(const NewWeapon&) { return true; }

std::atomic<ULONGLONG> g_bloodHitAt[2]{};  // the game thread's last hit by each player's knife
constexpr int kHiddenMax = 32;
uintptr_t g_hiddenBlood[kHiddenMax] = {};  // render thread
int g_hiddenCount = 0;

bool BloodlessUnit(uintptr_t unit) {
    const int k = unit ? NewWeaponOfUnit(unit) : -1;
    return k >= 0 && Bloodless(kNew[k]);
}

// One of the knife's own effect lists ("effect\efl\wp\..."): not the hit sparks or other effects it may carry.
bool WeaponListEffect(uintptr_t effect) {
    uintptr_t list = 0;
    char path[16]{};
    return mem::Read(effect + 0x190, list) && list && mem::SafeRead(reinterpret_cast<void*>(list + 4), path, sizeof(path) - 1) &&
           std::strncmp(path, "effect\\efl\\wp\\", 14) == 0;
}

void SetDrawn(uintptr_t effect, bool drawn) {
    uint8_t flags = 0;
    if (!mem::Read(effect + 5, flags)) return;
    const uint8_t want = drawn ? static_cast<uint8_t>(flags | 0x08) : static_cast<uint8_t>(flags & ~0x08);
    if (want != flags) mem::Write(effect + 5, want);
}

void TickBlood() {
    const ULONGLONG now = GetTickCount64();
    static ULONGLONG scanned[2] = {};
    for (int i = 0; i < 2 && actors::InGame(); ++i) {
        const uintptr_t p = actors::Player(i);
        uintptr_t held = 0;
        if (!p || !mem::Read(p + 0x2634, held) || !BloodlessUnit(held)) continue;
        const ULONGLONG hit = g_bloodHitAt[i].load(std::memory_order_relaxed);
        const bool afterHit = hit && now - hit < 600 && now - scanned[i] > 120;
        if (!afterHit && now - scanned[i] < 3000) continue;
        scanned[i] = now;
        uintptr_t found[16] = {};
        const int count = FindUnitEffects(p, held, found, 16);
        for (int f = 0; f < count; ++f) {
            if (!WeaponListEffect(found[f])) continue;
            bool known = false;
            for (int h = 0; h < g_hiddenCount; ++h) known |= g_hiddenBlood[h] == found[f];
            if (known || g_hiddenCount >= kHiddenMax) continue;
            g_hiddenBlood[g_hiddenCount++] = found[f];
            LOG("new weapons: blood effect %08X on player %d's %04X hidden", static_cast<unsigned>(found[f]), i + 1,
                PlayerHeldItem(p));
        }
    }
    const uintptr_t vtable = reinterpret_cast<uintptr_t>(mem::Rva(0xB6C268));
    for (int h = 0; h < g_hiddenCount;) {
        const uintptr_t effect = g_hiddenBlood[h];
        uintptr_t v = 0, parent = 0;
        const bool ours = mem::Read(effect, v) && v == vtable && mem::Read(effect + 0x18, parent) && BloodlessUnit(parent);
        if (ours) {
            SetDrawn(effect, false);
            ++h;
            continue;
        }
        if (v == vtable) SetDrawn(effect, true);  // reused for something else: drawn again
        g_hiddenBlood[h] = g_hiddenBlood[--g_hiddenCount];
    }
}

void RestoreBlood() {
    const uintptr_t vtable = reinterpret_cast<uintptr_t>(mem::Rva(0xB6C268));
    for (int h = 0; h < g_hiddenCount; ++h) {
        uintptr_t v = 0;
        if (mem::Read(g_hiddenBlood[h], v) && v == vtable) SetDrawn(g_hiddenBlood[h], true);
    }
    g_hiddenCount = 0;
}

// Game thread (NewWeaponsGameTick): the players' knife units given their holder's list.
void TickKnifeMotions() {
    for (int i = 0; i < 2; ++i) {
        const uintptr_t p = actors::Player(i);
        uint8_t female = 0;
        uintptr_t held = 0;
        if (!p || !mem::Read(p + 0x1AF8, female) || !mem::Read(p + 0x2634, held)) continue;
        for (int r = 0; r < 24; ++r) {
            const uintptr_t record = p + 0x21A0 + 4 + 0x30 * r;
            uint8_t inUse = 0;
            uint32_t id = 0;
            uintptr_t unit = 0, list = 0;
            if (!mem::Read(record + 0x29, inUse) || !inUse || !mem::Read(record + 4, id) || !IsKnifeItem(static_cast<uint16_t>(id & 0xFFFF)) ||
                !mem::Read(record + 0x2C, unit) || !unit)
                continue;
            const uintptr_t field = unit + (female ? 0xA90 : 0xA8C);
            char path[0x40]{};
            uintptr_t vtable = 0;
            if (!mem::Read(field, list) || !list || !mem::Read(list, vtable) || vtable != reinterpret_cast<uintptr_t>(mem::Rva(kMotionListVtable)) ||
                !mem::SafeRead(reinterpret_cast<void*>(list + 4), path, sizeof(path) - 1) ||
                !std::strstr(path, female ? "\\pl00\\" : "\\pl01\\"))  // the holder's own sex already (or ours: "trainer\...")
                continue;
            void* const hybrid = HybridList(list, female != 0);
            if (!hybrid || !mem::Write(field, reinterpret_cast<uintptr_t>(hybrid))) continue;
            LOG("knife motions: player %d's %04X (unit %08X) given its holder's list instead of %s", i + 1, id & 0xFFFF,
                static_cast<unsigned>(unit), path);
            if (held == unit) {  // in hand: its bank 5 again now
                using SetWeaponMotionFn = void(__fastcall*)(void* player, void* edx, int key, int slot);
                __try {
                    reinterpret_cast<SetWeaponMotionFn>(mem::Rva(0x75A7A0))(reinterpret_cast<void*>(p), nullptr, 0xE, 5);
                } __except (EXCEPTION_EXECUTE_HANDLER) {
                    LOG("knife motions: the weapon in hand's motions not refreshed");
                }
            }
        }
    }
}
}  // namespace

// inventory.cpp: the archive a new weapon's id loads (its base knife's), nullptr for every other id.
const char* NewWeaponArchive(uint16_t id) {
    const int k = ActiveOf(id);
    if (k >= 0) return kNew[k].base == 0x010E ? "uWp0e" : "uWp01";
    return IsNewWeapon(id) ? "uWp01" : nullptr;
}

// inventory.cpp / knife_icon.cpp: the trainer's name of an id's active weapon (nullptr: not a new weapon), whether the shared ids are the axes.
const char* NewWeaponLabel(uint16_t id) {
    const int k = ActiveOf(id);
    return k >= 0 ? kNew[k].name : nullptr;
}
bool NewWeaponAxes() { return g_axes.load(std::memory_order_relaxed); }

// knife_icon.cpp's drops (user, 2026-11-18: "the Majini may only drop kitchen and boot knives, nothing else, not even RE5's: those are the
// characters' weapons"): an expendable new weapon whose model is loaded, 0 when none.
uint16_t RandomDroppedWeapon(uint32_t roll) {
    if (!g_installed) return 0;
    uint16_t ready[8] = {};
    int count = 0;
    for (size_t k = 0; k < std::size(kNew) && count < 8; ++k)
        if (kNew[k].expendable && g_model[k].load(std::memory_order_acquire)) ready[count++] = kNew[k].id;
    return count ? ready[roll % static_cast<uint32_t>(count)] : 0;
}

// knife_icon.cpp's durability (user, 2026-11-18: "only the boot and kitchen knives are thrown away when they have no durability left, every
// other stays in the inventory until it is repaired").
bool ExpendableWeapon(uint16_t id) {
    const int k = ActiveOf(id);
    return k >= 0 && kNew[k].expendable;
}

void NoteNewWeaponUnit(uintptr_t unit, uint16_t id) {  // knife_icon.cpp: a drop (its model comes through the setModel hook)
    LOG("new weapons: %04X dropped as unit %08X", id, static_cast<unsigned>(unit));
}

// custom_models.cpp's setModel hook (the game's own call, on its thread): a new weapon's unit gets the weapon's model instead of its base
// knife's (2026-11-18: dressed from the render thread, a unit the game was remaking at the same time - the hatchet moved between the sheath
// and the inventory - froze the game twice).
// A unit of the other knife's class (made for the id's other weapon before "Haches de RE9..." changed: in the inventory, the sheath, the
// Organiser) wears the weapon built on its own skeleton.
void* NewWeaponModelFor(uintptr_t unit) {
    if (!g_installed || g_unloading.load()) return nullptr;
    const int k = NewWeaponOfUnit(unit);
    if (k < 0) return nullptr;
    uintptr_t vtable = 0;
    mem::Read(unit, vtable);
    const bool ownClass = vtable == reinterpret_cast<uintptr_t>(mem::Rva(kNew[k].base == 0x010E ? 0xC30A18 : 0xC30668));
    return (ownClass || !kNew[k].alt ? g_model[k] : g_altModel[k]).load(std::memory_order_acquire);
}

// Game thread (quick_knife.cpp's pad queries): the units made before the hook (a save's items at the injection) dressed once, at most
// every half second, one unit a time.
bool SetUnitModel(uintptr_t unit, void* model);
void NewWeaponsGameTick() {
    static DWORD last = 0;
    // The blood each call (every frame): on the game thread, the one that frees and reuses the effects (a write from the render thread
    // could land on an effect's memory just given to something else).
    if (g_unloading.load()) return;
    if (g_installed && actors::InGame()) TickBlood();
    if (!g_installed || GetTickCount() - last < 500 || !actors::InGame()) return;
    last = GetTickCount();
    TickKnifeMotions();
    for (int i = 0; i < 2; ++i) {
        const uintptr_t player = actors::Player(i);
        if (!player) continue;
        for (int r = 0; r < 24; ++r) {
            const uintptr_t record = player + 0x21A0 + 4 + 0x30 * r;
            uint8_t inUse = 0;
            uintptr_t unit = 0, model = 0;
            if (!mem::Read(record + 0x29, inUse) || !inUse || !mem::Read(record + 0x2C, unit) || !unit) continue;
            void* const ours = NewWeaponModelFor(unit);
            if (!ours || !mem::Read(unit + 0xA80, model) || !model || model == reinterpret_cast<uintptr_t>(ours)) continue;
            const bool ok = SetUnitModel(unit, ours);
            LOG("new weapons: unit %08X dressed on the game thread (%s)", static_cast<unsigned>(unit), ok ? "done" : "FAULT");
            return;
        }
    }
}

// knife.cpp's hit hook (game thread): a player's knife hit an enemy - its blood looked for (TickBlood).
void NoteKnifeHitForBlood(int player) {
    if (player >= 0 && player < 2) g_bloodHitAt[player] = GetTickCount64();
}

bool IsNewWeapon(uint16_t id) {
    for (const NewWeapon& w : kNew)
        if (w.id == id) return true;
    return false;
}
// knife_icon.cpp's Organiser icons: the knife an id's active weapon is built on (0: not a new weapon).
uint16_t NewWeaponBase(uint16_t id) {
    const int k = ActiveOf(id);
    return k >= 0 ? kNew[k].base : 0;
}

void RegisterNewWeapons() {
    Add({ .id = "test.new_weapon", .name = "Tester les nouvelles armes (haches RE9)",
          .help = "Recherche : installe les nouvelles armes (lignes vides des tables d'armes devenues des couteaux) et donne la hachette "
                  "de Leon et la Mortal Edge de HUNK (RE9) au joueur 1.",
          .category = "Diagnostic", .kind = Kind::Action,
          .run = [] { return InstallAll() && GiveItemTo(0, 0x0118, 1) && GiveItemTo(0, 0x0128, 1); },
          .available = [] { return actors::InGame(); } });
    Feature& axes = Add({ .id = "inventory.re9_axes", .name = "Haches de RE9 à la place des couteaux militaire et de survie",
                          .help = "Le couteau militaire et le couteau de survie de RE4 Remake et les deux haches de RE9 (la hachette de Leon et "
                                  "la Mortal Edge de HUNK) partagent deux places d'objet (le jeu n'en a pas d'autre de libre). Décoché : les "
                                  "deux couteaux. Coché : les deux haches. Ceux que tu as déjà deviennent l'autre arme ; une arme déjà en main "
                                  "garde son modèle jusqu'à ce que le jeu la refasse (la ranger et la reprendre, ou un chargement).",
                          .category = "Inventaire", .kind = Kind::Toggle, .available = [] { return game::IsSupported(); } });
    axes.set = [](bool on) {
        g_axes = on;
        RefreshNewWeaponLabels();
        return true;
    };
    OnFrame([] {
        if (g_unloading.load()) return;
        // The items may be in a save: installed before the game asks for them - as soon as the item tables exist, not only in a level (user,
        // 2026-11-29: the trainer loaded on the Organiser screen had not installed them, the chapter started with a kitchen knife the game
        // did not know - its loader thread crashed, then hung, the chapter could not start). Tried once a second until it works.
        static DWORD lastTry = 0;
        uintptr_t weapons = 0;
        const bool tables = game::IsSupported() && mem::Read(reinterpret_cast<uintptr_t>(mem::Rva(kInfoTables)) + 4, weapons) && weapons;
        if (!g_installed && (actors::InGame() || tables) && GetTickCount() - lastTry > 1000) {
            lastTry = GetTickCount();
            if (InstallAll()) LOG("new weapons: installed (%s)", actors::InGame() ? "in a level" : "out of a level: the Organiser, the title");
        }
        SyncVariants();
        TickModels();
        if (kNamesOn) TickNames();
    });
    OnRestore([] {
        // First of all (before custom_models.cpp releases the models): no unit dressed with them any more.
        g_unloading = true;
        for (auto& model : g_model) model = nullptr;
        for (auto& model : g_altModel) model = nullptr;
        RestoreRenames();
        RestoreBlood();
        for (auto& patch : g_iconTablePatches) patch->Restore();  // the game's table back (ours stays allocated)
        g_iconTablePatches.clear();
    });
}
}  // namespace features
