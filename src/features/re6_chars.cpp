// RE6's characters in RE5 (user, 2026-11-12: "import RE6's characters and add them to the trainer's character choice so I can play
// Chris RE6, Leon RE6, Jake...; each one with his own moves by default"; "don't forget the costumes, to change them with the trainer's
// costume option").
//
// tools/re6_char_import.py turns one RE6 costume (body, head and hands: four models in RE6) into one RE5 model on RE5's player skeleton
// with its textures, in an RE5 archive DataDir\re6\<character>_<variant>.arc (its model at pawn\r6\<tag>\model). The trainer:
//  - lets the game open it as Image\Archive\re6\<tag>.arc: CreateFile of that path is sent to the data folder (nothing is written into
//    the game's folders);
//  - loads it once in a level (inventory.cpp's LoadArchive: sResource::Load of an rArchive, the reference kept);
//  - plays it on the base character (a man on Chris, a woman on Jill: their moves, sounds and hit shapes): swaps.cpp's resource list
//    hook gives the player its model path instead of the base's, at the next load (a checkpoint restart).
#include "common/actors.hpp"
#include "common/features.hpp"
#include "common/i18n.hpp"
#include "common/log.hpp"
#include "common/mem.hpp"
#include "features/re6_chars.hpp"

#include <windows.h>
#include <MinHook.h>

#include <algorithm>
#include <atomic>
#include <cstring>
#include <cwctype>
#include <mutex>
#include <string>
#include <vector>

namespace features {
bool LoadWeaponArchive(const char* name);  // inventory.cpp: Image\Archive\<name>, the reference kept
bool UnloadWeaponArchive(const char* name);  // inventory.cpp: its reference given back

namespace {
struct Re6Character {
    const char* name;     // shown
    const char* key;      // file names: <key>_<variant>.arc
    bool female;
    struct Costume {
        const char* suffix;  // RE6's archive suffix (uPlNN<Name><suffix>.arc), the file <key>_<suffix>.arc
        const char* label;   // shown (user, 2026-11-29: "Omake00 / Omake01 mean nothing to me")
    };
    std::vector<Costume> variants;
    int perCharacter;     // per_character.cpp's row (its free melee / swap tabs)
};
// RE6's playable characters and their costumes (archives uPlNN<Name><Variant>.arc of nativePC\arc\DX9; tools/re6_import_all.py builds
// them all). Left out: DebugId, and Omake02 (a stand-in of RE6: an 1800-vertex block figure, the same for every character).
const std::vector<Re6Character> kAllCharacters = {
    { "Leon (RE6)", "leon", false, { { "Usa", N_("Blouson (Tall Oaks)") }, { "Asia", N_("Chine") }, { "Omake00", N_("Pirate rouge") },
                                     { "Omake01", N_("Pirate bleu") } }, 8 },
    { "Helena (RE6)", "helena", true, { { "Usa", N_("Tall Oaks") }, { "Asia", N_("Chine") }, { "Omake00", N_("Uniforme bleu") },
                                        { "Omake01", N_("Uniforme kaki") } }, 9 },  // Debola (Deborah on her back): removed, user
    { "Chris (RE6)", "chris", false, { { "Asia", N_("Chine") }, { "Europe", N_("Edonia") }, { "Bad", N_("Civil (bar)") },
                                       { "Omake00", N_("Kimono bleu") }, { "Omake01", N_("Kimono rose") } }, 0 },
    { "Piers (RE6)", "piers", false, { { "Asia", N_("Chine") }, { "Europe", N_("Edonia") }, { "Canon", N_("Bras muté") },
                                       { "Personal", N_("Civil") }, { "Omake00", N_("Combinaison jaune") },
                                       { "Omake01", N_("Combinaison bleue") } }, 10 },
    { "Jake (RE6)", "jake", false, { { "Asia", N_("Chine") }, { "Europe", N_("Edonia") }, { "Monitor", N_("Captivité") },
                                     { "Omake00", N_("Doudoune noire") }, { "Omake01", N_("Doudoune violette") } }, 11 },
    { "Sherry (RE6)", "sherry", true, { { "Asia", N_("Chine") }, { "Europe", N_("Edonia") }, { "Monitor", N_("Captivité") },
                                        { "Omake00", N_("Uniforme marin bleu") }, { "Omake01", N_("Uniforme marin rouge") } }, 12 },
    // Snow (Jake, Sherry) left out: the same as Edonia (user, 2026-11-29). Ada's B (RE6's bare body of one piece) removed (user,
    // 2026-11-30: "I asked you to remove Ada without clothes").
    { "Ada (RE6)", "ada", true, { { "A", N_("Tenue principale") }, { "Carla", N_("Carla (robe)") },
                                  { "Omake00", N_("Robe chinoise blanche") }, { "Omake01", N_("Robe chinoise dorée") } }, 13 },
    { "Agent (RE6)", "helper", false, { { "Normal", N_("Normal") } }, 14 },
    // RE4 (2005, UHD): tools/re4_char_import.py --all (user, 2026-11-30: "do as the RE6 models with RE4's Leon and Ada, every costume").
    // Leon's Em\pl00 / pl08 / pl09 / pl10 / pl19, Ada's pl16 / pl0c / pl0b / pl12 (pl02, the dress again with a cloth skirt: left out).
    { "Leon (RE4)", "re4leon", false, { { "jacket", N_("Veste") }, { "tshirt", N_("T-shirt") }, { "vest", N_("Gilet tactique") },
                                        { "rpd", N_("RPD") }, { "mafia", N_("Mafieux") } }, 8 },
    { "Ada (RE4)", "re4ada", true, { { "dress", N_("Robe chinoise") }, { "tactical", N_("Tactique") }, { "red", N_("Tenue rouge courte") } }, 13 },  // the red dress (bonus) removed: user
    // HUNK: RE4's (Em\pl06), and RE4 remake's (its Mercenaries, _Mercenaries/Character/ch/chi3/chi300) as a costume of it (user,
    // 2026-12-01: "not another character, a costume of the RE4 HUNK"; tools/re_char_import.py, left out of the public build).
    { "HUNK (RE4)", "re4hunk", false, { { "normal", N_("Normal") }, { "re4r", N_("RE4 Remake") } }, 8 },
    // RE9 and RE4 remake (RE Engine): tools/re_char_import.py --all (user, 2026-11-30). RE9 Leon's parts Character/ch/ch01/0100/..., RE4
    // remake's _Chainsaw/Character/ch/<cha0>/<cha000>/... (its DLC costumes c004..c007 from dlc\re_dlc_stm_*.pak).
    { "Leon (RE9)", "re9leon", false, { { "jacket", N_("Veste") }, { "tactical", N_("Tactique (protections)") },
                                        { "vest", N_("Chemise et harnais") }, { "jacket2", N_("Veste (variante)") } }, 8 },
    // RE4 remake's Leon: cha002 jacket, cha000 T-shirt, cha001 its tactical vest over it, cha008 RPD, cha003 mafia; DLC cha004 blue bomber
    // jacket, cha005 ruffled shirt, cha006 fur coat, cha007 adventurer (pictures 2026-11-30; their DLC names not checked).
    { "Leon (RE4 Remake)", "re4rleon", false, { { "c002", N_("Veste") }, { "c000", N_("T-shirt") }, { "c001", N_("Gilet tactique") },
                                                { "c008", N_("RPD") }, { "c003", N_("Mafieux") }, { "c004", N_("Blouson bleu (DLC)") },
                                                { "c005", N_("Chemise à jabot (DLC)") }, { "c006", N_("Manteau à fourrure (DLC)") },
                                                { "c007", N_("Tenue d'aventurier (DLC)") } }, 8 },
    // cha2 is Ada, cha3 Luis (cha301: Luis tied up in a sack, a cutscene's - left out).
    // Their Mercenaries costumes (user, 2026-12-01): Luis's other clothes (chi101), Ada's Chinese dress (cha801), her RE2 clothes (cha803).
    { "Luis (RE4 Remake)", "re4rluis", false, { { "c300", N_("Normal") }, { "m101", N_("Tenue des Mercenaires") } }, 8 },
    { "Ada (RE4 Remake)", "re4rada", true, { { "c200", N_("Tenue principale") }, { "m801", N_("Robe chinoise") },
                                               { "m803", N_("Tenue de RE2") } }, 13 },
    // His Mercenaries clothes (user, 2026-12-01: "the second Wesker costume is missing"): chj000 the tactical vest, chj001 the jacket.
    { "Wesker (RE4 Remake)", "re4rwesker", false, { { "c600", N_("Normal") }, { "m000", N_("Mercenaires (gilet)") },
                                                    { "m001", N_("Mercenaires (veste)") } }, 8 },
    { "Krauser (RE4 Remake)", "re4rkrauser", false, { { "c700", N_("Béret et gilet") }, { "c701", N_("T-shirt") } }, 8 },
    // Chris of RE7 and RE8 (user, 2026-12-01: "the three Chris costumes I asked for"; tools/re_char_import.py rechris): Not a Hero's body
    // with the masked head of RE7 Trainer+ (em9402, its filter on the right), RE8's coat (ch09/3000) and combat vest (ch09/3200).
    // re7_nah8: Not a Hero's outfit with RE8 Chris's head instead of the helmet (user, 2026-12-01).
    { "Chris (RE Engine)", "rechris", false, { { "re7_nah", N_("Not a Hero (RE7)") }, { "re7_nah8", N_("Not a Hero (RE7), tête de RE8") },
                                               { "re8_coat", N_("Manteau (RE8)") }, { "re8_vest", N_("Gilet tactique (RE8)") } }, 0 },
};

struct Selection {
    int character = -1;  // Characters() index, -1 none
    int costume = 0;
    std::string tag;     // <key>_<variant> lowercase
    std::string modelPath;
    std::string key;     // the archive's load name (re6\\<tag>@<version>): its held resources
    std::atomic<bool> loaded{ false };
    std::atomic<bool> failed{ false };
};
Selection g_sel[2];
std::mutex g_selLock;

std::string Lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::wstring Re6Dir() { return logx::DataDir() + L"\\re6"; }

bool ArchiveExists(const std::string& tag) {
    const std::wstring path = Re6Dir() + L"\\" + std::wstring(tag.begin(), tag.end()) + L".arc";
    return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES;
}

// Both builds know every character (user, 2026-12-02: "update the public version with the RE Engine models - there are still fixes to
// make, but it will be cool for people to test"; from 2026-11-30 to then the public build left RE9's, RE4 remake's and RE7 / RE8's Chris
// out). The public release comes as two zips (user, 2026-12-02: "a copy without the RE Engine models, 485 MB is getting heavy; from now on
// always a public version with them and one without"), the same DLL: the public build lists only the costumes whose archive is installed
// (data\re6, copied by the loader), and a character with none left goes (the RE Engine ones of the zip without them). They are the list's
// last: the others keep their indices (saved character choices, settings rows). The test build lists every one ("(non importé)" when
// missing). New characters go at the list's end.
const std::vector<Re6Character>& Characters() {
#ifdef RE5TP_PUBLIC
    static const std::vector<Re6Character> installed = [] {
        std::vector<Re6Character> kept;
        for (Re6Character c : kAllCharacters) {
            const std::string key = c.key;
            std::erase_if(c.variants, [&key](const Re6Character::Costume& v) { return !ArchiveExists(Lower(key + "_" + v.suffix)); });
            if (!c.variants.empty()) kept.push_back(std::move(c));
        }
        LOG("RE6 characters: %zu of %zu listed (their archives installed)", kept.size(), kAllCharacters.size());
        return kept;
    }();
    return installed;
#else
    return kAllCharacters;
#endif
}

// ---- Image\Archive\re6\<file> opened from the data folder ----------------------------------------------------------------------
using CreateFileAFn = HANDLE(WINAPI*)(LPCSTR, DWORD, DWORD, LPSECURITY_ATTRIBUTES, DWORD, DWORD, HANDLE);
using CreateFileWFn = HANDLE(WINAPI*)(LPCWSTR, DWORD, DWORD, LPSECURITY_ATTRIBUTES, DWORD, DWORD, HANDLE);
CreateFileAFn g_createA = nullptr;
CreateFileWFn g_createW = nullptr;
std::atomic<int> g_redirectLogs{ 0 };

// The part after "...\image\archive\re6\" (case insensitive), or empty.
template <class Ch>
std::wstring Redirected(const Ch* path) {
    if (!path) return {};
    std::wstring w;
    for (const Ch* p = path; *p; ++p) w.push_back(static_cast<wchar_t>(*p));
    std::wstring low = w;
    for (wchar_t& c : low) c = static_cast<wchar_t>(std::towlower(c));
    for (wchar_t& c : low)
        if (c == L'/') c = L'\\';
    static const std::wstring marker = L"image\\archive\\re6\\";
    const size_t at = low.find(marker);
    if (at == std::wstring::npos) return {};
    // "<tag>@<version>.arc": the version only makes the game's path new (it keeps what it loaded under a path).
    std::wstring rest = w.substr(at + marker.size());
    const size_t v = rest.find(L'@'), dot = rest.rfind(L'.');
    if (v != std::wstring::npos && dot != std::wstring::npos && dot > v) rest.erase(v, dot - v);
    return Re6Dir() + L"\\" + rest;
}

HANDLE WINAPI HookCreateFileA(LPCSTR name, DWORD access, DWORD share, LPSECURITY_ATTRIBUTES sa, DWORD disposition, DWORD flags,
                              HANDLE tmpl) {
    const std::wstring to = Redirected(name);
    if (!to.empty() && g_createW) {
        if (g_redirectLogs.fetch_add(1) < 20) LOG("RE6 characters: %s opened from %ls", name, to.c_str());
        return g_createW(to.c_str(), access, share, sa, disposition, flags, tmpl);
    }
    return g_createA(name, access, share, sa, disposition, flags, tmpl);
}

HANDLE WINAPI HookCreateFileW(LPCWSTR name, DWORD access, DWORD share, LPSECURITY_ATTRIBUTES sa, DWORD disposition, DWORD flags,
                              HANDLE tmpl) {
    const std::wstring to = Redirected(name);
    if (!to.empty()) {
        if (g_redirectLogs.fetch_add(1) < 20) LOG("RE6 characters: %ls opened from %ls", name, to.c_str());
        return g_createW(to.c_str(), access, share, sa, disposition, flags, tmpl);
    }
    return g_createW(name, access, share, sa, disposition, flags, tmpl);
}

bool EnsureFileHooks() {
    static bool done = false, ok = false;
    if (done) return ok;
    done = true;
    HMODULE base = GetModuleHandleW(L"kernelbase.dll");
    if (!base) base = GetModuleHandleW(L"kernel32.dll");
    void* a = base ? reinterpret_cast<void*>(GetProcAddress(base, "CreateFileA")) : nullptr;
    void* w = base ? reinterpret_cast<void*>(GetProcAddress(base, "CreateFileW")) : nullptr;
    if (!a || !w) {
        LOG("RE6 characters: CreateFile not found");
        return false;
    }
    // W first: the A hook calls it for the redirected paths.
    if (MH_CreateHook(w, reinterpret_cast<void*>(&HookCreateFileW), reinterpret_cast<void**>(&g_createW)) != MH_OK ||
        MH_EnableHook(w) != MH_OK || MH_CreateHook(a, reinterpret_cast<void*>(&HookCreateFileA), reinterpret_cast<void**>(&g_createA)) != MH_OK ||
        MH_EnableHook(a) != MH_OK) {
        LOG("RE6 characters: the CreateFile hooks failed");
        return false;
    }
    ok = true;
    LOG("RE6 characters: archives Image\\Archive\\re6\\* read from %ls", Re6Dir().c_str());
    return true;
}

// ---- the archive's resources held --------------------------------------------------------------------------------------------------
// The archive's resources are not held by the archive: a stage change released the model and its textures, the model was made again
// from the archive at the player's load but its textures were not ready at its first draw (2026-11-12 08:46: the game crashed in the
// material code VA 0x5F3D41 reading [[material +0x24 = base rTexture] +0xCC]+0x30, the texture's engine data). Every resource of the
// archive is asked of sResource::Load (RVA 0x48B70, flags 1 = now) once loaded, and its reference kept.
using ResLoadFn = void*(__fastcall*)(void* mgr, void* edx, void* type, const char* path, unsigned flags);
constexpr uintptr_t kModelDti = 0xE4B598, kTextureDti = 0xE4A7E4;  // rModel / rTexture (their GetDTI, vtables VA 0x10B61AC / 0x10B0E24)
constexpr uint32_t kTypeModel = 0x58A15856, kTypeTexture = 0x241F5DEB;

struct Held {
    std::string tag;
    std::vector<void*> resources;
};
std::vector<Held> g_held;
// The costume each player wears (user, 2026-12-01: "crash memory overrun" choosing a third costume in a row - every archive chosen once
// stayed held until a load, and every trainer reload left its instance's held ones to the game for good): the archive key given to the
// player at its last load (exact), or, before any load seen by this instance, the costume tag of the model it already wears. Kept held;
// every other one released at once.
std::string g_wornKey[2];
std::string g_wornTag[2];

// The imported character whose model each player was given at its last load (-1: the base's own model): its settings row
// (settings_rows.hpp) follows the model really played, not the menu's choice waiting for the next load.
std::atomic<int> g_played[2] = { -1, -1 };

// The worn costume's shoulder binds (user, 2026-11-30, RE4 remake / RE9 characters: "the shoulders are hideous" - a square block once the
// arm is raised): tools/re_char_import.py puts each vertex shared between a collar bone and its arm on RE5's shoulder helper 62 / 64,
// bound half way between their bind turns, and writes those turns in <tag>.shoulders (joints 5, 6, 10, 11: 3x3, columns the axes);
// player.cpp ApplyShoulderHelpers turns 62 / 64 half way between the collar bone and the arm each frame, as RE Engine's own rig.
struct ShoulderBinds {
    bool has = false;
    float m[4][9]{};
    float lift = 0.0f;  // line 900: the hips' lift on the ground (tools/re_char_import.py lift_line)
    bool grip = false;  // line 901: the left hand put on the handgun (tools/re_char_import.py grip_line)
};
ShoulderBinds g_shoulders[2];
std::mutex g_shoulderLock;

void LoadShoulders(int player, const std::string& tag) {
    ShoulderBinds sb;
    if (!tag.empty()) {
        const std::wstring path = Re6Dir() + L"\\" + std::wstring(tag.begin(), tag.end()) + L".shoulders";
        FILE* f = nullptr;
        if (_wfopen_s(&f, path.c_str(), L"r") == 0 && f) {
            int found = 0, id = 0;
            while (fscanf_s(f, "%d", &id) == 1) {
                float v[9]{};
                bool ok = true;
                for (float& x : v) ok = ok && fscanf_s(f, "%f", &x) == 1;
                const int slot = id == 5 ? 0 : id == 6 ? 1 : id == 10 ? 2 : id == 11 ? 3 : -1;
                if (!ok) break;
                if (slot >= 0) {
                    std::memcpy(sb.m[slot], v, sizeof(v));
                    found |= 1 << slot;
                }
                if (id == 900) sb.lift = std::clamp(v[0], 0.0f, 30.0f);
                if (id == 901) sb.grip = v[0] > 0.5f;
            }
            fclose(f);
            sb.has = found == 15;
        }
        LOG("RE6 characters: player %d's shoulder helpers %s (%s.shoulders)", player + 1, sb.has ? "driven" : "not driven", tag.c_str());
    }
    std::lock_guard<std::mutex> lock(g_shoulderLock);
    g_shoulders[player] = sb;
}

// The entries of an RE5 archive (name, type hash), read from the file.
std::vector<std::pair<std::string, uint32_t>> ArchiveEntries(const std::string& tag) {
    std::vector<std::pair<std::string, uint32_t>> out;
    const std::wstring path = Re6Dir() + L"\\" + std::wstring(tag.begin(), tag.end()) + L".arc";
    HANDLE f = g_createW ? g_createW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr)
                         : CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return out;
    uint8_t head[8]{};
    DWORD got = 0;
    if (ReadFile(f, head, 8, &got, nullptr) && got == 8 && std::memcmp(head, "ARC", 4) == 0) {
        const uint16_t count = static_cast<uint16_t>(head[6] | head[7] << 8);
        std::vector<uint8_t> table(static_cast<size_t>(count) * 0x50);
        if (ReadFile(f, table.data(), static_cast<DWORD>(table.size()), &got, nullptr) && got == table.size()) {
            for (uint16_t i = 0; i < count; ++i) {
                const uint8_t* e = table.data() + 0x50 * i;
                uint32_t type = 0;
                std::memcpy(&type, e + 64, 4);
                out.emplace_back(std::string(reinterpret_cast<const char*>(e), strnlen(reinterpret_cast<const char*>(e), 64)), type);
            }
        }
    }
    CloseHandle(f);
    return out;
}

void* LoadResource(void* mgr, void* dti, const char* path) {
    __try {
        return reinterpret_cast<ResLoadFn>(mem::Rva(0x48B70))(mgr, nullptr, dti, path, 1);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return nullptr;
    }
}

bool HoldResources(const std::string& tag, const std::string& key) {
    for (const Held& h : g_held)
        if (h.tag == key) return true;
    void* mgr = nullptr;
    if (!mem::Read(reinterpret_cast<uintptr_t>(mem::Rva(0xE34580)), mgr) || !mgr) return false;
    Held held{ key, {} };
    int failed = 0;
    for (const auto& [name, type] : ArchiveEntries(tag)) {
        void* dti = type == kTypeModel ? mem::Rva(kModelDti) : type == kTypeTexture ? mem::Rva(kTextureDti) : nullptr;
        if (!dti) continue;
        void* res = LoadResource(mgr, dti, name.c_str());
        uint32_t state = 0;
        if (!res || !mem::Read(reinterpret_cast<uintptr_t>(res) + 0x4C, state) || !(state & 1) || (state & 0x10)) {
            ++failed;
            LOG("RE6 characters: %s not loaded (state %08X)", name.c_str(), state);
        }
        if (res) held.resources.push_back(res);
    }
    LOG("RE6 characters: %s: %zu resources held, %d not loaded", tag.c_str(), held.resources.size(), failed);
    if (held.resources.empty() || failed) return false;
    g_held.push_back(std::move(held));
    return true;
}

// Every held resource of `tag` still loaded (the swap is refused otherwise).
bool Ready(const std::string& key) {
    for (const Held& h : g_held) {
        if (h.tag != key) continue;
        for (void* res : h.resources) {
            uint32_t state = 0;
            if (!mem::Read(reinterpret_cast<uintptr_t>(res) + 0x4C, state) || !(state & 1) || (state & 0x10)) return false;
        }
        return true;
    }
    return false;
}

// ---- research guard: a material whose base texture has no engine data --------------------------------------------------------
// VA 0x5F3C50 (thiscall(material, context), ret 4) sets a material's constants; at VA 0x5F3D38 it multiplies its colour by
// [[material +0x24 = base rTexture] +0xCC = the engine texture] +0x30 without testing +0xCC (its later code at VA 0x5F3E89 tests it).
// Leon's model crashed there twice with +0xCC null (2026-11-12): the call is skipped then, the texture's path logged.
using MaterialFn = void(__fastcall*)(void* self, void* edx, void* context);
MaterialFn g_material = nullptr;

uintptr_t NoEngineTexture(void* self) {
    __try {
        const uintptr_t tex = *reinterpret_cast<uintptr_t*>(reinterpret_cast<uintptr_t>(self) + 0x24);
        if (tex && !*reinterpret_cast<uintptr_t*>(tex + 0xCC)) return tex;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    return 0;
}

void __fastcall HookMaterial(void* self, void* edx, void* context) {
    if (const uintptr_t tex = NoEngineTexture(self)) {
        static std::vector<uintptr_t> told;
        if (told.size() < 64 && std::find(told.begin(), told.end(), tex) == told.end()) {
            told.push_back(tex);
            char path[65]{};
            uint32_t state = 0, vtable = 0;
            mem::SafeRead(reinterpret_cast<void*>(tex + 4), path, 64);
            mem::Read(tex + 0x4C, state);
            mem::Read(tex, vtable);
            LOG("RE6 characters: material %p's texture %p (vtable %08X, state %08X) \"%s\" has no engine texture: its constants skipped",
                self, reinterpret_cast<void*>(tex), vtable, state, path);
        }
        return;
    }
    g_material(self, edx, context);
}

bool EnsureMaterialGuard() {
    static bool done = false, ok = false;
    if (done) return ok;
    done = true;
    uint8_t* target = mem::Rva(0x1F3C50);
    const uint8_t expected[] = { 0x55, 0x8B, 0xEC, 0x83, 0xE4, 0xF0, 0x51, 0x8B, 0x55, 0x08 };
    if (!mem::IsGameCode(target, sizeof(expected)) || std::memcmp(target, expected, sizeof(expected)) != 0) {
        LOG("RE6 characters: material guard: unexpected bytes %s", mem::Hex(target, sizeof(expected)).c_str());
        return false;
    }
    mem::EnsureExecutable(target, sizeof(expected));
    if (MH_CreateHook(target, reinterpret_cast<void*>(&HookMaterial), reinterpret_cast<void**>(&g_material)) != MH_OK ||
        MH_EnableHook(target) != MH_OK)
        return false;
    ok = true;
    LOG("RE6 characters: material guard installed at %p", target);
    return true;
}

// ---- loading the chosen archive in a level --------------------------------------------------------------------------------------
// The chosen archive loaded (quiet: from the level's loading, no message drawn from that thread).
void LoadSelections(bool quiet) {
    for (Selection& s : g_sel) {
        if (s.character < 0 || s.loaded.load() || s.failed.load()) continue;
        if (!ArchiveExists(s.tag)) {
            s.failed = true;
            LOG("RE6 characters: archive re6\\%s.arc missing", s.tag.c_str());
            if (!quiet) Toast("Archive re6\\" + s.tag + ".arc absente : lancer tools/re6_char_import.py", false);
            continue;
        }
        if (!EnsureFileHooks() || !EnsureMaterialGuard()) {
            s.failed = true;
            continue;
        }
        // The archive's name carries the file's write time (a new build is loaded again), its model path is read from it.
        WIN32_FILE_ATTRIBUTE_DATA info{};
        const std::wstring file = Re6Dir() + L"\\" + std::wstring(s.tag.begin(), s.tag.end()) + L".arc";
        GetFileAttributesExW(file.c_str(), GetFileExInfoStandard, &info);
        char version[16];
        sprintf_s(version, "%08lx", info.ftLastWriteTime.dwLowDateTime);
        const std::string name = "re6\\" + s.tag + "@" + version;
        for (const auto& [entry, type] : ArchiveEntries(s.tag))
            if (type == kTypeModel) s.modelPath = entry;
        s.key = name;
        if (LoadWeaponArchive(name.c_str()) && HoldResources(s.tag, name)) {
            s.loaded = true;
            LOG("RE6 characters: %s loaded (model %s)%s", name.c_str(), s.modelPath.c_str(),
                quiet ? " in the player's loading" : ": restart at the checkpoint to play it");
            if (!quiet) Toast(std::string(Characters()[s.character].name) + " prêt : recommencer au point de passage", true);
        } else {
            s.failed = true;
            LOG("RE6 characters: re6\\%s.arc could not be loaded", s.tag.c_str());
            if (!quiet) Toast("L'archive re6\\" + s.tag + ".arc n'a pas pu être chargée (trainer.log)", false);
        }
    }
}

// The archives of costumes no longer chosen given back once a load has made the players again (user, 2026-11-29: "crash memory overrun"
// at the twelfth costume tried in one session - every archive and its resources stayed held). The ones chosen now are kept (the one a
// player wears until the next load is the one chosen, or the one just left: released at that load).
void ReleaseResource(void* res) {  // (no object to unwind here: __try)
    using ResReleaseFn = void(__fastcall*)(void* res, void* edx);
    __try {
        reinterpret_cast<ResReleaseFn>(mem::Rva(0x4F3E0))(res, nullptr);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}
void ReleaseHeld(bool all) {
    for (auto it = g_held.begin(); it != g_held.end();) {
        bool keep = false;
        for (int i = 0; i < 2 && !all; ++i)
            keep = keep || it->tag == g_sel[i].key || it->tag == g_wornKey[i] ||
                   (!g_wornTag[i].empty() && it->tag.rfind("re6\\" + g_wornTag[i] + "@", 0) == 0);
        if (keep) {
            ++it;
            continue;
        }
        for (void* res : it->resources) ReleaseResource(res);
        LOG("RE6 characters: %s %s: its %zu resources released", it->tag.c_str(), all ? "(trainer unloaded)" : "neither chosen nor worn",
            it->resources.size());
        UnloadWeaponArchive(it->tag.c_str());
        it = g_held.erase(it);
    }
}
void ReleaseUnused() { ReleaseHeld(false); }

// The imported character player 1 already wears when no load has told it (the trainer reloaded in the middle of a level - user,
// 2026-11-30: his settings row at once, not Chris's until the next checkpoint): the unit's model resource (the first rModel among its
// fields, vtable VA 0x10B61AC) named pawn\r6\<key>_<costume>_<build>\model. Once per player unit (a few thousand guarded reads).
void DetectPlayed(uintptr_t p) {
    if (g_played[0].load() >= 0) return;  // (known from the load)
    const uintptr_t vtable = reinterpret_cast<uintptr_t>(mem::Rva(0xCB61AC));
    for (uintptr_t off = 0; off < 0x2000; off += 4) {
        uintptr_t r = 0, v = 0;
        // Only aligned pointers looked into (2026-11-30: an odd value read as a pointer faulted, caught, in crash.log at each load).
        if (!mem::Read(p + off, r) || r < 0x10000 || (r & 3) != 0 || !mem::Read(r, v) || v != vtable) continue;
        char path[65]{};
        if (!mem::SafeRead(reinterpret_cast<void*>(r + 4), path, 64)) continue;
        const std::string model = Lower(path);
        // A character gathering several games' costumes (user, 2026-12-01: "after your reload it takes my character for Chris RE5: the
        // knife on the attack key, the knife parries - I play Chris RE8"): rechris' files are rechris_<game>_<costume> but its models
        // pawn\r6\<game>chris_<costume>_<build> (tools/re_char_import.py FILE_KEY): each costume's model folder tried, its file tag kept.
        for (int c = 0; c < Re6CharacterCount(); ++c) {
            const std::string key = Lower(Characters()[c].key);
            if (key.size() < 3 || key.compare(0, 2, "re") != 0) continue;
            for (const Re6Character::Costume& v : Characters()[c].variants) {
                const std::string suffix = Lower(v.suffix);
                if (suffix.size() < 5 || suffix[0] != 'r' || suffix[1] != 'e' || !std::isdigit(static_cast<unsigned char>(suffix[2])) ||
                    suffix[3] != '_')
                    continue;
                const std::string folder = std::string("pawn\\r6\\") + suffix.substr(0, 3) + key.substr(2) + "_" + suffix.substr(4) + "_";
                if (model.rfind(folder, 0) != 0) continue;
                const std::string tag = key + "_" + suffix;
                g_played[0] = c;
                LOG("RE6 characters: player 1 already wears %s %s (model %s at +0x%X): its own per-character settings", Characters()[c].name,
                    tag.c_str(), path, static_cast<unsigned>(off));
                LoadShoulders(0, tag);
                g_wornTag[0] = tag;
                return;
            }
        }
        for (int c = 0; c < Re6CharacterCount(); ++c)
            if (model.rfind(Lower(std::string("pawn\\r6\\") + Characters()[c].key + "_"), 0) == 0) {
                g_played[0] = c;
                LOG("RE6 characters: player 1 already wears %s (model %s at +0x%X): its own per-character settings", Characters()[c].name,
                    path, static_cast<unsigned>(off));
                // Its costume's tag: pawn\r6\<key>_<costume>_<build>\model.
                std::string folder = model.substr(8, model.find('\\', 8) == std::string::npos ? std::string::npos : model.find('\\', 8) - 8);
                if (const size_t cut = folder.rfind('_'); cut != std::string::npos) folder.resize(cut);
                LoadShoulders(0, folder);
                g_wornTag[0] = folder;
                return;
            }
        return;  // (the first model found: the base's own)
    }
}

void Tick() {
    static uintptr_t lastPlayer = 0, lastJoints = 0;
    if (!actors::InGame()) return;
    const uintptr_t p = actors::Player(0);
    uintptr_t joints = 0;
    if (p) mem::Read(p + 0x318, joints);
    // A load made the players again (a new player, or the same address with new joints - a checkpoint restart may reuse it): what they
    // wore before is no longer drawn.
    if (p && joints && (p != lastPlayer || joints != lastJoints)) {
        lastPlayer = p;
        lastJoints = joints;
        std::lock_guard<std::mutex> lock(g_selLock);
        // What the players wear from this load: the costume given at it (Re6ModelPath), or none.
        for (int i = 0; i < 2; ++i) {
            g_wornKey[i] = g_played[i].load() >= 0 && g_sel[i].loaded.load() ? g_sel[i].key : std::string();
            g_wornTag[i].clear();
        }
        DetectPlayed(p);
        ReleaseUnused();
    }
    // A costume's archive rebuilt on the disk while chosen (user, 2026-11-30: "no difference on Leon" - RE9 Leon reconverted, the same
    // costume kept: its archive was loaded once and never read again): loaded again (its new write time names it), worn at the next load;
    // the old one released by ReleaseUnused then. Checked once a second.
    static DWORD lastCheck = 0;
    const DWORD now = GetTickCount();
    if (now - lastCheck >= 1000) {
        lastCheck = now;
        for (Selection& sel : g_sel) {
            if (sel.character < 0 || !sel.loaded.load() || sel.key.empty()) continue;
            WIN32_FILE_ATTRIBUTE_DATA info{};
            const std::wstring file = Re6Dir() + L"\\" + std::wstring(sel.tag.begin(), sel.tag.end()) + L".arc";
            if (!GetFileAttributesExW(file.c_str(), GetFileExInfoStandard, &info)) continue;
            char version[16];
            sprintf_s(version, "%08lx", info.ftLastWriteTime.dwLowDateTime);
            if (sel.key == "re6\\" + sel.tag + "@" + version) continue;
            LOG("RE6 characters: re6\\%s.arc rebuilt (%s -> @%s): loaded again", sel.tag.c_str(), sel.key.c_str(), version);
            sel.failed = false;
            sel.loaded = false;
        }
        // A costume chosen, then another before any load: the first one given back at once (not kept until the next load).
        std::lock_guard<std::mutex> lock(g_selLock);
        ReleaseUnused();
    }
    LoadSelections(false);
}
}  // namespace

// swaps.cpp's resource list hook, before the player's list goes to the game (user, 2026-11-29: "from the main menu I get Chris first and
// need a reload to have Leon"): the archive loaded right there, so the first load of the player already has its model.
void Re6PrepareForLoad() { LoadSelections(true); }

int Re6CharacterCount() { return static_cast<int>(Characters().size()); }
const char* Re6CharacterName(int i) { return i >= 0 && i < Re6CharacterCount() ? Characters()[i].name : ""; }
const char* Re6CharacterKey(int i) { return i >= 0 && i < Re6CharacterCount() ? Characters()[i].key : ""; }
bool Re6CharacterFemale(int i) { return i >= 0 && i < Re6CharacterCount() && Characters()[i].female; }

std::vector<std::string> Re6Costumes(int i) {
    std::vector<std::string> out;
    if (i < 0 || i >= Re6CharacterCount()) return out;
    for (const Re6Character::Costume& v : Characters()[i].variants) {
        const std::string tag = Lower(std::string(Characters()[i].key) + "_" + v.suffix);
        out.push_back(ArchiveExists(tag) ? std::string(v.label) : std::string(v.label) + " (non importé)");
    }
    return out;
}

void Re6Select(int player, int character, int costume) {
    if (player < 0 || player > 1) return;
    std::lock_guard<std::mutex> lock(g_selLock);
    Selection& s = g_sel[player];
    if (character < 0 || character >= Re6CharacterCount()) {
        s.character = -1;
        s.tag.clear();
        s.modelPath.clear();
        s.loaded = false;
        s.failed = false;
        return;
    }
    const Re6Character& c = Characters()[character];
    costume = std::clamp(costume, 0, static_cast<int>(c.variants.size()) - 1);
    const std::string tag = Lower(std::string(c.key) + "_" + c.variants[costume].suffix);
    if (s.character == character && s.tag == tag) return;
    s.character = character;
    s.costume = costume;
    s.tag = tag;
    s.modelPath.clear();  // read from the archive when it is loaded
    s.failed = false;
    s.loaded = false;  // LoadArchive keeps every archive loaded once: it returns at once the second time
    LOG("RE6 characters: player %d -> %s %s", player + 1, c.name, c.variants[costume].suffix);
}

int Re6Selected(int player) { return player >= 0 && player < 2 ? g_sel[player].character : -1; }
int Re6SelectedCostume(int player) { return player >= 0 && player < 2 ? g_sel[player].costume : 0; }

// swaps.cpp's resource list hook (the level's loading): the model path for this player, when its archive is loaded.
const char* Re6ModelPath(int player) {
    if (player < 0 || player > 1) return nullptr;
    Selection& s = g_sel[player];
    if (s.character < 0 || !s.loaded.load()) {
        g_played[player] = -1;
        return nullptr;
    }
    if (!Ready(s.key)) {
        LOG("RE6 characters: %s's resources are not all loaded: player %d keeps the base's model", s.tag.c_str(), player + 1);
        g_played[player] = -1;
        return nullptr;
    }
    if (g_played[player].exchange(s.character) != s.character)
        LOG("RE6 characters: player %d plays %s: its own per-character settings", player + 1, Characters()[s.character].name);
    LoadShoulders(player, s.tag);
    return s.modelPath.c_str();
}

// settings_rows.hpp (swaps.cpp): the imported character a player plays now (its model given at the last load), or -1.
int Re6Played(int player) { return player >= 0 && player < 2 ? g_played[player].load() : -1; }

// player.cpp ApplyShoulderHelpers: the worn costume's collar bones' and arms' bind turns (5, 6, 10, 11), when it has them.
bool Re6ShoulderBinds(int player, float (&out)[4][9]) {
    if (player < 0 || player > 1 || Re6Played(player) < 0) return false;
    std::lock_guard<std::mutex> lock(g_shoulderLock);
    if (!g_shoulders[player].has) return false;
    std::memcpy(out, g_shoulders[player].m, sizeof(out));
    return true;
}

// player.cpp ApplyInvertedPose: the worn RE Engine costume's hips' lift in RE6's ground pose and slide (user, 2026-12-01: "every RE Engine
// character has its backside in the ground in the ground pose after an RE6 slide or roll").
float Re6GroundLift(int player) {
    if (player < 0 || player > 1 || Re6Played(player) < 0) return 0.0f;
    std::lock_guard<std::mutex> lock(g_shoulderLock);
    return g_shoulders[player].lift;
}

// player.cpp ApplyAimGrip: the worn RE Engine costume's left hand put on the handgun (its shoulders put it elsewhere than Chris's / Jill's).
bool Re6OwnGrip(int player) {
    if (player < 0 || player > 1 || Re6Played(player) < 0) return false;
    std::lock_guard<std::mutex> lock(g_shoulderLock);
    return g_shoulders[player].grip;
}

void RegisterRe6Characters() {
    OnFrame(Tick);
    // The trainer unloaded (a hot reload): every archive and resource this instance holds given back (user, 2026-12-01: "crash memory
    // overrun" after a morning of reloads and rebuilt costumes - each instance's held costumes, a rebuilt one under a new name each time,
    // stayed loaded for good). The worn model keeps its own references (the game's model holds its textures); the next instance loads
    // the chosen costume again at its start.
    OnRestore([] {
        std::lock_guard<std::mutex> lock(g_selLock);
        ReleaseHeld(true);
    });
}
}  // namespace features
