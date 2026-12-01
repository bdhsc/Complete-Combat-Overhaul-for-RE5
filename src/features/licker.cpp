// Licker pounce (user, 2026-10-15): when a licker (uEm32, vtable RVA 0xB79060) jumps on a player it goes through
// its actions 0x26 AtkMount -> 0x28 MountHold (the player is driven by it: P+0x10E0 = 0x80000000, motion bank F,
// F/2D) -> 0x29 MountFinish (~5 s later, the player dies) unless the partner hits it: then 0x2A MountMiss (the player
// throws it off, motion F/2F) or 0x31 DmgBlown. Enemies request their actions through RequestAction (vtable +0xDC,
// core RVA 0x759030, thiscall(action, flag, 0, -1, 0) like the AI dispatcher RVA 0x675370). Asking the licker for
// MountMiss one second into the hold freed Chris with his own animation (user-verified).
// The base game has no struggle prompt for it: "Se libérer seul d'un licker" adds one (mash the keys the game uses to
// struggle out of a Majini grab: Q / D on AZERTY = A / D on QWERTY, read by scan code); full gauge = MountMiss,
// otherwise the game goes on (death). Independent from Sheva's rescue (her own box).
//
// Native struggles (Majini grab, licker tongue...): the on-screen prompts are units of sActionButton ([RVA 0xDB1794],
// the struggle one at +0x270); the "mash" type is updated by RVA 0x366320, the "wiggle left/right" type by RVA
// 0x3664A0 (thiscall(unit, ?, 1, player) ret 0xC, returns 1 when won). Each left/right alternation (game buttons 2 / 3,
// sBioPad::Triggered RVA 0x39A3E0 = thiscall(button, pad)) adds 1.5 to the gauge unit +0x2C, capped by +0x30 = 40:
// about 27 alternations (2026-10-15, measured). "Échappements automatiques" fills the gauge before the check;
// "Débattement facile" multiplies what each alternation adds.
#include "features/dying.hpp"

#include "common/i18n.hpp"
#include "common/actors.hpp"
#include "common/features.hpp"
#include "common/game.hpp"
#include "common/log.hpp"
#include "common/mem.hpp"
#include "hooks/hooks.hpp"

#include <windows.h>
#include <MinHook.h>
#include <imgui.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace features {
bool EscapeCooldown(uintptr_t enemy);  // wesker_moves.cpp: just out of a knife escape (2.5 s): nothing forced on it
bool EnsurePlayerDamageHook();  // player.cpp: SubHealth hooks (actors and players)
bool EnsureEnemyActionHook();   // action_log.cpp: the enemies' request core hook (RVA 0x759030)
const char* UnitClassName(uintptr_t object);  // parry.cpp: its DTI class name
bool StartReversedNeckBreak(uintptr_t majini);  // wesker_moves.cpp: a failed back grab's end
float WorldTimeSpeed();         // time_speed.cpp: sFps +0x2C, the world's time speed (the inventory's slow motion too)
bool PauseMenuIsShown();        // pickup.cpp: the pause menu on screen
bool EnsurePauseMenuWatch();    // pickup.cpp: its watch
uint16_t PlayerHeldItem(uintptr_t player);  // knife.cpp
bool IsKnifeItem(uint16_t id);              // inventory.cpp
bool KnifeUnusable(int playerIndex);        // inventory.cpp: "Rien" or its knife broken, no inventory knife in hand
bool KnifeSlotHoldsKnife(int playerIndex);  // inventory.cpp: the sheath's highlighted place holds a knife
bool SheathKnifeBroken(int player);         // knife_icon.cpp
uint16_t KnifeSlotItem(int playerIndex);    // inventory.cpp: the knife slot's item (the sheath's highlighted place)
int SheathActivePlace(int playerIndex);     // inventory.cpp: the highlighted place
int SheathPlaceCount();                     // inventory.cpp
uint16_t SheathPlaceItem(int playerIndex, int place);  // inventory.cpp: a place's item (0 the main one), 0 empty
void KnifeWearUnits(int player, float units, const char* what);  // knife_icon.cpp: "Durabilité du couteau"
bool RawButtonHeld(int button, int pad);    // quick_knife.cpp: as the player really holds it
int Player1Pad();                           // movement.cpp
bool PadHeldMask(uint32_t& mask);           // movement.cpp
void RequestKnifeGrabEscape(uintptr_t holder);  // wesker_moves.cpp: Leon's knife escape once the game let player 1 go

namespace {

constexpr uintptr_t kLickerVtableRva = 0xB79060;
constexpr uint32_t kMountHold = 0x28;
constexpr uint32_t kMountMiss = 0x2A;
constexpr UINT kScanLeft = 0x1E;   // A on QWERTY, Q on AZERTY
constexpr UINT kScanRight = 0x20;  // D
constexpr DWORD kMinHoldMs = 600;  // the licker must be settled in its hold before it accepts MountMiss
// Lost in Nightmares' axe man (uEm27, the Executioner's cEm20 actions; user, 2026-10-26: "like the licker, alone you
// cannot get free of its grab"): its catch AtkCatch 0x17 takes player 1 into AtkExecCatch 0x30 (logged, then AtkExecKill
// 0x31 kills him) or lifts him into AtkHanging 0x18 (then AtkHangingTate 0x1A / Skewer 0x1B). A hit reaction of his
// frees him (logged: the RE6 parry's Dmg 0x1D during ExecCatch); the escape asks the reaction of "Réaction du bourreau
// à la libération" (user, 2026-10-26: kneeling looked odd): Dmg 0x1D (by default), DmgKneelDown 0x1C (a melee prompt for
// the players) or Back 0x02 (a step back). The same list replaces the Dmg 0x1D-0x1F the game asks for him or the
// Executioner (uEm20) during their catch (AtkExecCatch 0x30, AtkHanging 0x18): a release by the partner's hits.
// Its own option and number of presses (user, 2026-10-26: its execution is faster than the licker's finish, he killed
// before the 25 presses), a shorter settle time.
constexpr uintptr_t kHangerVtableRva = 0xB74E38;
constexpr uint32_t kHanging = 0x18, kHangingEscape = 0x19, kExecCatch = 0x30, kKneelDown = 0x1C;
// The spider parasite (uEm0b, vtable RVA 0xB6E318; user, 2026-10-27: "like the licker, a prompt to get free alone, its
// own option and number of presses"): its leap AtkCatch, then AtkCatchHit (player 1 in its event cEm0bActAtkCatchHit_PL)
// and AtkCatchLoop hold him; the escape asks AtkCatchEnd (its own end of the hold: it falls off), else DmgBlown. Its
// actions are found by class name in its table (+0x10D0 count, +0x10DC objects).
constexpr uintptr_t kSpiderVtableRva = 0xB6E318;
enum HolderKind { kLicker = 0, kAxeMan = 1, kSpider = 2, kHolderKinds };
constexpr DWORD kMinHoldMsOf[kHolderKinds] = { kMinHoldMs, 200, 300 };
constexpr const char* kHolderNames[kHolderKinds] = { "licker", "axe man", "spider parasite" };
constexpr uint32_t kReleaseReactions[] = { 0x1D, 0x1C, 0x02 };
std::atomic<int> g_releaseReaction{ 0 };

}  // namespace
// The Executioner (uEm20) or Lost in Nightmares' axe man (uEm27, the Executioner's cEm20 actions): wesker_moves.cpp's knife escape plays
// Mendez's (RE4 Remake) against them.
bool ExecutionerLike(uintptr_t enemy) {
    uintptr_t vtable = 0;
    const uintptr_t base = reinterpret_cast<uintptr_t>(mem::Base());
    return enemy && mem::Read(enemy, vtable) && (vtable == base + 0xB748A8 || vtable == base + kHangerVtableRva);
}
namespace {

uint32_t ReleaseReaction() {
    const int r = g_releaseReaction.load(std::memory_order_relaxed);
    return kReleaseReactions[r >= 0 && r < static_cast<int>(std::size(kReleaseReactions)) ? r : 0];
}

// The class name of a unit's action `action` ("" if none).
const char* ActionNameOf(uintptr_t unit, uint32_t action) {
    uint32_t count = 0;
    uintptr_t table = 0, object = 0;
    if (!mem::Read(unit + 0x10D0, count) || action >= count || count > 0x200 || !mem::Read(unit + 0x10DC, table) || !table ||
        !mem::Read(table + 4 * action, object) || !object)
        return "";
    const char* name = UnitClassName(object);
    return name ? name : "";
}

// The index of a unit's action by class name, -1 if none.
int ActionIndexOf(uintptr_t unit, const char* name) {
    uint32_t count = 0;
    if (!mem::Read(unit + 0x10D0, count) || count > 0x200) return -1;
    for (uint32_t k = 0; k < count; ++k)
        if (std::strcmp(ActionNameOf(unit, k), name) == 0) return static_cast<int>(k);
    return -1;
}

// The spider parasite on player 1's head: within 80 cm of him across, 60-220 cm above his feet.
bool OnPlayer1Head(uintptr_t enemy, uintptr_t p1) {
    float e[3]{}, p[3]{};
    if (!mem::SafeRead(reinterpret_cast<void*>(enemy + 0x30), e, sizeof(e)) ||
        !mem::SafeRead(reinterpret_cast<void*>(p1 + 0x30), p, sizeof(p)))
        return false;
    const float dx = e[0] - p[0], dz = e[2] - p[2], up = e[1] - p[1];
    return dx * dx + dz * dz < 80.0f * 80.0f && up > 60.0f && up < 220.0f;
}

// The enemy of that kind holding player 1 with no escape of the game's (a licker in MountHold, the axe man in
// AtkExecCatch / AtkHanging, the spider parasite in AtkCatchHit / AtkCatchLoop), and the action that frees him.
// The spider's hold (recorded 2026-10-27, scratchpad spiderrec.py): AtkCatch 0xB (leap) -> AtkCatchHit 0xC (player 1 in
// its event, his motion 0xFC8, 1.3 s) -> AtkCatchLoop 0xE (player 1 free again: plaga_stick_in 0x82, then he walks with
// it on his head) -> by itself ~5 s later AtkCatchEnd 0x10 (it falls off: motions 0x31, 0x1B, then Getup 0xA) while
// player 1 plays plaga_stick_out 0x83 (motion 0x063). So its hold is not an event of player 1's all along.
uintptr_t HolderOfPlayer1(int kind, uint32_t* escape = nullptr) {
    const uintptr_t p1 = actors::Player(0);
    uint32_t p1Action = 0;
    if (!p1 || !mem::Read(p1 + 0x10E0, p1Action) || (p1Action != 0x80000000 && kind != kSpider)) return 0;
    const uintptr_t vtable = reinterpret_cast<uintptr_t>(
        mem::Rva(kind == kLicker ? kLickerVtableRva : kind == kAxeMan ? kHangerVtableRva : kSpiderVtableRva));
    for (uintptr_t enemy : actors::Enemies()) {
        uintptr_t vt = 0;
        uint32_t action = 0;
        if (!mem::Read(enemy, vt) || vt != vtable || !mem::Read(enemy + 0x10E0, action)) continue;
        if (kind == kLicker && action == kMountHold) {
            if (escape) *escape = kMountMiss;
            return enemy;
        }
        if (kind == kAxeMan && (action == kHanging || action == kExecCatch)) {
            if (escape) *escape = ReleaseReaction();
            return enemy;
        }
        if (kind == kSpider) {
            const char* name = ActionNameOf(enemy, action);
            if (std::strcmp(name, "cEm0bActAtkCatchHit") != 0 && std::strcmp(name, "cEm0bActAtkCatchLoop") != 0) continue;
            if (!OnPlayer1Head(enemy, p1)) continue;  // on player 2
            int end = ActionIndexOf(enemy, "cEm0bActAtkCatchEnd");
            if (end < 0) end = ActionIndexOf(enemy, "cEm0bActDmgBlown");
            if (end < 0) continue;  // no way to free him: no prompt
            if (escape) *escape = static_cast<uint32_t>(end);
            return enemy;
        }
    }
    return 0;
}

bool RequestEnemyAction(uintptr_t enemy, uint32_t action) {
    using RequestFn = bool(__fastcall*)(void* self, void* edx, int action, int flag, int a, int b, int c);
    uintptr_t vtable = 0, fn = 0;
    if (!mem::Read(enemy, vtable) || !mem::Read(vtable + 0xDC, fn) || !fn) return false;
    __try {
        return reinterpret_cast<RequestFn>(fn)(reinterpret_cast<void*>(enemy), nullptr, static_cast<int>(action), 1, 0, -1, 0);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

std::string KeyName(UINT scan) {
    wchar_t wide[32]{};
    if (!GetKeyNameTextW(static_cast<LONG>(scan << 16), wide, 32)) return "?";
    char utf8[64]{};
    WideCharToMultiByte(CP_UTF8, 0, wide, -1, utf8, sizeof(utf8), nullptr, nullptr);
    return utf8;
}

bool GameInFront() {
    DWORD pid = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &pid);
    return pid == GetCurrentProcessId();
}

// The trainer's grab gauges count the game's time (user, 2026-10-31: paused after a back grab, its bar emptied and
// Chris died in the pause; "the same with the inventory's time"): none in the pause menu or with the game in the
// background, the world's time speed otherwise (stopped or slowed by the inventory's slow motion, "Vitesse du temps").
float GameTimeFactor() {
    if (!GameInFront() || PauseMenuIsShown()) return 0.0f;
    return WorldTimeSpeed();
}

bool PadTriggered(int button, int pad) {
    using TriggeredFn = bool(__fastcall*)(void* bioPad, void* edx, int button, int pad);
    uintptr_t bioPad = 0;
    if (!mem::Read(reinterpret_cast<uintptr_t>(mem::Rva(0xE49C40)), bioPad) || !bioPad) return false;
    __try {
        return reinterpret_cast<TriggeredFn>(mem::Rva(0x39A3E0))(reinterpret_cast<void*>(bioPad), nullptr, button, pad);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

std::atomic<bool> g_autoEscape{ false };
std::atomic<bool> g_easyStruggle{ false };
std::atomic<float> g_easyFactor{ 3.0f };
// "Désaisie au couteau (Leon, RE4 Remake)" (user, 2026-11-12: "escape from any grab as long as there is a knife in the current sheath or
// the sheath in hand, with this animation [Leon's RE4 Remake knife escape]; during the grabs an attack prompt must appear to trigger the
// escape, as well as the usual mashing; later other RE4 Remake animations better suited to the dogs or the Executioner, for now the same one
// for every escape; a slider for the durability it uses, down to 0 to make it free" - durability, not stamina). While player 1 is held - a
// struggle prompt of the game's on screen (a Majini from the front - not its back hold -, a dog, a licker's tongue...) or a trainer hold of this file
// (the licker's pounce, the axe man, the spider parasite) - with a usable knife (in hand, or in the sheath's highlighted place), the
// trainer's prompt asks for the attack key. Pressed: the game's struggle won at its next update (its gauge full, as "Échappements
// automatiques"), a trainer hold's escape asked once it is settled; then Leon's knife escape on player 1 (wesker_moves.cpp: the knife put in
// his hand for it) and the knife worn by the slider's units ("Durabilité du couteau"). Not while dying without "Se débattre en étant
// mourant" (no struggle then).
constexpr int kFireButton = 0x0E;           // the game's attack button
std::atomic<bool> g_knifeEscapeOn{ false };
std::atomic<float> g_knifeEscapeWear{ 5.0f };
std::atomic<bool> g_knifeWin{ false };      // player 1's next struggle update is won (Struggle, game thread)
std::atomic<bool> g_knifeWon{ false };      // it was (Struggle -> TickKnifeEscape)
std::atomic<bool> g_knifePrompt{ false };   // the prompt on screen
std::atomic<DWORD> g_knifeEscapedAt{ 0 };   // the last knife escape made (KnifeGrabEscapeRecent)
DWORD g_knifeAskedAt = 0;                   // render thread: the press waiting for its escape (0 = none)
uintptr_t g_knifeHolder = 0;                // render thread: its grabber (0: not known)
int g_knifeKind = -1;                       // a trainer hold's kind, -1 the game's struggle
uintptr_t g_knifeHoldSeen = 0;              // the hold seen, since (a trainer hold's escape waits until it is settled)
DWORD g_knifeHoldSince = 0;
bool g_knifePrevFire = true;                // the attack key at the last tick (held as the grab began: a new press needed)
// "Prise de dos : se libérer en appuyant" (user, 2026-10-30: from behind "Chris se libère automatiquement, taper la
// touche ne fait qu'accélérer"): the struggle updates (mash RVA 0x366320, wiggle 0x3664A0) take a byte flag, their 2nd
// stack argument, that adds one step to the gauge every [sActionButton +0xDFC] seconds (their unit's timer +0x20): the
// game sets it for a Majini's back hold (cEm10ActBackHold 0x9B), not for its front grab. Cleared for player 1's back
// hold: only his presses fill the gauge, within the slider's seconds (a bar shows them), else the Majini breaks his neck
// (wesker_moves.cpp: Chris's own neck break reversed) and he dies.
// "Saisies mortelles en étant mourant" (user, 2026-10-30: "toutes les saisies alors qu'on est mourant tuent immédiatement
// le personnage avec le finisher", no struggle, no rescue by the partner). Player 1 dying (the grabs come with "Saisie
// en étant mourant"):
// - a Majini's front grab (cEm10ActNeckHang 0x99, its update RVA 0x8119A0: a state byte at the action +0x14; state 1
//   plays the grab-in motion 0x60D (female +0x3C) and bites (0x600) once it ends, its +0x388 bit 4 or frame 120): its
//   grab-in cut once settled (frame 30: its frame set to 120, and player 1's own grab-in in his event, bank F, to the
//   same frame - user: his arms still struggled, out of step), so the bite comes at once with its own blend; then
//   state 2, the choking bite 0x600 during which he can still struggle free (user: "impossible de se débattre"), ends
//   at its frame 90 into the final bite 0x60E (the prompt removed, he is thrown down): cut there at once too (the first
//   version sped the grabber and Chris up x8 until the bite, user: "ça accélère toute l'anim, très moche"); the bite
//   kills (dying.cpp Re6DyingHitKills: his dying time emptied). Other grabs with a struggle prompt (a dog...) bite at
//   their own time and kill the same way;
// - a Majini's back hold: its neck break at once (wesker_moves.cpp, as a missed "Prise de dos" escape);
// - a licker's pounce: its MountFinish 0x29 once settled in its hold;
// - the Executioner (uEm20) / Lost in Nightmares' axe man (uEm27): the lift AtkHanging 0x18 its AI asks after its catch
//   becomes its execution AtkExecCatch 0x30 (he is thrown down, then AtkExecKill 0x31), its other choice there.
std::atomic<bool> g_fatalGrabs{ false };
constexpr float kGrabInSettled = 30.0f, kGrabInEnd = 120.0f;  // NeckHang's grab-in frames
constexpr float kChokeEnd = 90.0f;                              // its choking bite's last frame (state 2)
constexpr uint32_t kMountFinish = 0x29;
std::atomic<bool> g_backPresses{ false };
std::atomic<float> g_backSeconds{ 4.0f };
std::atomic<uintptr_t> g_backHolder{ 0 };  // the Majini holding player 1 from behind (render thread writes)
std::atomic<float> g_backLeft{ 0.0f };      // 0..1 of the time left (the bar)
DWORD g_backLast = 0;                        // render thread: the last tick
float g_backElapsed = 0.0f;                  // render thread: the game's time held, ms (GameTimeFactor)
bool g_backFailed = false;

struct Struggle {
    uintptr_t licker = 0;
    DWORD since = 0;
    DWORD last = 0;
    float gauge = 0;
    bool freed = false;
    bool blocked = false;  // dying without "Se débattre en étant mourant": no struggle (as for the game's grabs)
    int stickSide = 0;     // the side the pad's left stick was last pushed to (-1 left, 1 right)
};
Struggle g_struggle[kHolderKinds];
std::atomic<bool> g_escapeOn[kHolderKinds]{};
Feature* g_escape[kHolderKinds] = {};

void TickEscape(int kind) {
    Struggle& g_struggle = features::g_struggle[kind];
    if (!game::IsSupported() || !actors::InGame()) {
        g_struggle = {};
        return;
    }
    uint32_t escape = kMountMiss;
    const uintptr_t licker = HolderOfPlayer1(kind, &escape);
    const DWORD now = GetTickCount();
    if (!licker) {
        g_struggle.licker = 0;
        return;
    }
    if (licker != g_struggle.licker) {
        g_struggle = {};
        g_struggle.licker = licker;
        g_struggle.since = g_struggle.last = now;
        uint32_t holding = 0;
        mem::Read(licker + 0x10E0, holding);
        LOG("%s %08X holds player 1 (its action %X %s, escape %X %s): struggle", kHolderNames[kind],
            static_cast<unsigned>(licker), holding, ActionNameOf(licker, holding), escape, ActionNameOf(licker, escape));
    }
    g_struggle.blocked = Player1Dying() && !DyingStruggleAllowed() && !GrabRescueActive();
    if (g_struggle.freed || g_struggle.blocked) {
        g_struggle.last = now;
        return;
    }
    const float dt = static_cast<float>(now - g_struggle.last) / 1000.0f * GameTimeFactor();
    g_struggle.last = now;
    g_struggle.gauge -= 0.12f * dt;  // slows down if the player stops mashing
    if (g_struggle.gauge < 0) g_struggle.gauge = 0;
    float needed = g_escape[kind] && g_escape[kind]->value >= 1 ? g_escape[kind]->value : 25.0f;
    if (g_easyStruggle.load(std::memory_order_relaxed)) needed /= g_easyFactor.load(std::memory_order_relaxed);
    // The game's own left / right buttons (keyboard and pad alike), as its wiggle prompts read them.
    uint8_t pad = 0;
    mem::Read(actors::Player(0) + 0x2D9C, pad);
    for (int button = 2; button <= 3; ++button)
        if (PadTriggered(button, pad) && GameInFront()) g_struggle.gauge += 1.0f / needed;
    // A pad's left stick: its directions never reach the button queries (user, 2026-10-26: the gauge did not move on a
    // pad). Each push to the other side counts as a press.
    float x = 0.0f, y = 0.0f;
    hooks::PadLeftStick(x, y);
    const int side = x < -0.5f ? -1 : x > 0.5f ? 1 : 0;
    if (side && side != g_struggle.stickSide && GameInFront()) g_struggle.gauge += 1.0f / needed;
    if (side) g_struggle.stickSide = side;
    if (g_autoEscape.load(std::memory_order_relaxed) || GrabRescueActive()) g_struggle.gauge = 1.0f;
    if (g_struggle.gauge >= 1.0f) {
        g_struggle.gauge = 1.0f;
        if (now - g_struggle.since < kMinHoldMsOf[kind]) return;
        g_struggle.freed = RequestEnemyAction(licker, escape);
        LOG("%08X: struggle won, its escape %X %s", static_cast<unsigned>(licker), escape,
            g_struggle.freed ? "accepted" : "refused");
    }
}

void DrawStruggle() {
    int kind = 0;
    while (kind < kHolderKinds && (!g_escapeOn[kind].load(std::memory_order_relaxed) || !g_struggle[kind].licker ||
                                   g_struggle[kind].freed || g_struggle[kind].blocked))
        ++kind;
    if (kind == kHolderKinds) return;
    const Struggle& g_struggle = features::g_struggle[kind];
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    const ImVec2 screen = ImGui::GetIO().DisplaySize;
    const std::string text = i18n::Tr("Débats-toi !   ") + KeyName(kScanLeft) + "  /  " + KeyName(kScanRight) + i18n::Tr("   (gauche / droite)");
    const ImVec2 size = ImGui::CalcTextSize(text.c_str());
    const float width = size.x > 260 ? size.x + 40 : 300;
    const ImVec2 box(screen.x * 0.5f - width * 0.5f, screen.y * 0.72f);
    dl->AddRectFilled(box, ImVec2(box.x + width, box.y + size.y + 46), IM_COL32(15, 10, 10, 210), 6);
    dl->AddText(ImVec2(box.x + (width - size.x) * 0.5f, box.y + 10), IM_COL32(255, 230, 200, 255), text.c_str());
    const ImVec2 bar(box.x + 20, box.y + size.y + 20);
    const float barWidth = width - 40;
    dl->AddRectFilled(bar, ImVec2(bar.x + barWidth, bar.y + 14), IM_COL32(60, 40, 35, 255), 3);
    dl->AddRectFilled(bar, ImVec2(bar.x + barWidth * g_struggle.gauge, bar.y + 14), IM_COL32(220, 70, 50, 255), 3);
}
using StruggleFn = int(__fastcall*)(void* unit, void* edx, void* a, int b, void* player);
StruggleFn g_mash = nullptr;
StruggleFn g_wiggle = nullptr;

int Struggle(StruggleFn original, void* unit, void* edx, void* a, int b, void* player) {
    const bool mine = player && reinterpret_cast<uintptr_t>(player) == actors::Player(0);
    if (mine && g_backPresses.load(std::memory_order_relaxed) && g_backHolder.load(std::memory_order_relaxed))
        b &= ~0xFF;  // the back hold: no filling with time
    const uintptr_t u = reinterpret_cast<uintptr_t>(unit);
    float max = 0, before = 0;
    if (mine && mem::Read(u + 0x30, max) && max > 0 &&
        (g_autoEscape.load(std::memory_order_relaxed) || GrabRescueActive() || g_knifeWin.load(std::memory_order_relaxed)))
        mem::Write(u + 0x2C, max);
    mem::Read(u + 0x2C, before);
    const int won = original(unit, edx, a, b, player);
    if (mine && won && g_knifeWin.exchange(false)) g_knifeWon = true;  // "Désaisie au couteau": its press won the struggle
    if (mine && !won && max > 0 && g_easyStruggle.load(std::memory_order_relaxed)) {
        float after = 0;
        if (mem::Read(u + 0x2C, after) && after > before) {
            after = before + (after - before) * g_easyFactor.load(std::memory_order_relaxed);
            mem::Write(u + 0x2C, after > max ? max : after);
        }
    }
    return won;
}

int __fastcall HookMash(void* unit, void* edx, void* a, int b, void* player) { return Struggle(g_mash, unit, edx, a, b, player); }

// A Majini holding player 1 from behind (its action's class cEm10ActBackHold, not ...BackHoldDmg), within 2.5 m.
uintptr_t BackHolder(uintptr_t p1) {
    float pos[3]{};
    if (!mem::SafeRead(reinterpret_cast<void*>(p1 + 0x30), pos, sizeof(pos))) return 0;
    for (uintptr_t e : actors::Enemies()) {
        uint32_t action = 0, count = 0;
        uintptr_t table = 0, object = 0;
        float at[3]{};
        if (!mem::Read(e + 0x10E0, action) || action != 0x9B || !mem::Read(e + 0x10D0, count) || action >= count ||
            count > 0x200 || !mem::Read(e + 0x10DC, table) || !table || !mem::Read(table + 4 * action, object) || !object)
            continue;
        const char* cls = UnitClassName(object);
        if (!cls || std::strcmp(cls, "cEm10ActBackHold") != 0 ||
            !mem::SafeRead(reinterpret_cast<void*>(e + 0x30), at, sizeof(at)) ||
            (at[0] - pos[0]) * (at[0] - pos[0]) + (at[2] - pos[2]) * (at[2] - pos[2]) > 250.0f * 250.0f)
            continue;
        return e;
    }
    return 0;
}

void TickBackHold() {
    const uintptr_t p1 = actors::InGame() ? actors::Player(0) : 0;
    uint32_t action = 0;
    const uintptr_t holder = p1 && mem::Read(p1 + 0x10E0, action) && action == 0x80000000 ? BackHolder(p1) : 0;
    const DWORD now = GetTickCount();
    if (!holder) {
        g_backHolder = 0;
        g_backFailed = false;
        return;
    }
    if (holder != g_backHolder.load()) {
        g_backHolder = holder;
        g_backLast = now;
        g_backElapsed = 0.0f;
        g_backFailed = false;
        LOG("back grab: Majini %08X holds player 1 from behind, %.1f s to struggle free", static_cast<unsigned>(holder),
            g_backSeconds.load());
    }
    if (g_backFailed) return;
    const float window = std::max(0.5f, g_backSeconds.load(std::memory_order_relaxed)) * 1000.0f;
    g_backElapsed += static_cast<float>(now - g_backLast) * GameTimeFactor();
    g_backLast = now;
    const float elapsed = g_backElapsed;
    g_backLeft = std::max(0.0f, 1.0f - elapsed / window);
    if (elapsed < window) return;
    g_backFailed = true;
    LOG("back grab: not freed in time");
    if (!StartReversedNeckBreak(holder)) LOG("back grab: the neck break could not start");
}

// The time left to struggle free, under the game's prompt.
void DrawBackHold() {
    if (!g_backPresses.load(std::memory_order_relaxed) || !g_backHolder.load(std::memory_order_relaxed) || g_backFailed)
        return;
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    const ImVec2 screen = ImGui::GetIO().DisplaySize;
    const float width = 260.0f;
    const ImVec2 bar(screen.x * 0.5f - width * 0.5f, screen.y * 0.80f);
    dl->AddRectFilled(ImVec2(bar.x - 4, bar.y - 4), ImVec2(bar.x + width + 4, bar.y + 12), IM_COL32(15, 10, 10, 200), 4);
    dl->AddRectFilled(bar, ImVec2(bar.x + width * g_backLeft.load(std::memory_order_relaxed), bar.y + 8),
                      IM_COL32(220, 70, 50, 255), 3);
}
int __fastcall HookWiggle(void* unit, void* edx, void* a, int b, void* player) { return Struggle(g_wiggle, unit, edx, a, b, player); }

bool HookStruggle(uintptr_t rva, const uint8_t* expected, size_t n, void* detour, void** original, const char* what) {
    uint8_t* target = mem::Rva(rva);
    if (!mem::IsGameCode(target, n) || std::memcmp(target, expected, n) != 0) {
        LOG("%s: unexpected bytes %s", what, mem::Hex(target, n).c_str());
        return false;
    }
    mem::EnsureExecutable(target, n);
    MH_STATUS st = MH_CreateHook(target, detour, original);
    if (st != MH_OK && st != MH_ERROR_ALREADY_CREATED) return false;
    st = MH_EnableHook(target);
    if (st != MH_OK && st != MH_ERROR_ENABLED) return false;
    LOG("%s hook installed at %p", what, target);
    return true;
}

// Licker pounce drain (user, 2026-10-15): native grabs drain health (a Majini bite: 3 HP per frame through the player
// SubHealth, ~180 HP/s at 60 FPS, measured). The licker's MountHold update (action vtable slot 7, RVA 0x492B00,
// thiscall, held player at +0x20) only runs while the game runs: the drain is applied there, per second of game time
// ([RVA 0xDB209C] +0x24 = seconds of the frame), through the player SubHealth (RVA 0x77C950, so infinite health and
// invincibility still protect), never below 1 HP (the licker's finish kills).
using MountHoldFn = void(__fastcall*)(void* action, void* edx);
MountHoldFn g_mountHold = nullptr;
std::atomic<bool> g_drainOn{ false };
std::atomic<float> g_drainRate{ 200.0f };
float g_drainDebt = 0;

void __fastcall HookMountHold(void* action, void* edx) {
    g_mountHold(action, edx);
    if (!g_drainOn.load(std::memory_order_relaxed)) return;
    uintptr_t held = 0, clock = 0;
    float dt = 0;
    const uintptr_t p1 = actors::Player(0);
    if (!p1 || !mem::Read(reinterpret_cast<uintptr_t>(action) + 0x20, held) || held != p1) return;
    if (!mem::Read(reinterpret_cast<uintptr_t>(mem::Rva(0xDB209C)), clock) || !clock || !mem::Read(clock + 0x24, dt)) return;
    if (dt <= 0 || dt > 0.25f) return;
    g_drainDebt += g_drainRate.load(std::memory_order_relaxed) * dt;
    if (g_drainDebt < 1.0f) return;
    int16_t health = 0;
    if (!mem::Read(p1 + 0x1364, health)) return;
    int amount = static_cast<int>(g_drainDebt);
    g_drainDebt -= static_cast<float>(amount);
    if (amount > health - 1) amount = health - 1;
    if (amount <= 0) return;
    using SubHealthFn = void(__fastcall*)(void* self, void* edx, int16_t amount);
    reinterpret_cast<SubHealthFn>(mem::Rva(0x77C950))(reinterpret_cast<void*>(p1), nullptr, static_cast<int16_t>(amount));
}

bool EnsureDrainHook() {
    static bool hooked = false;
    if (!hooked) {
        const uint8_t prologue[] = { 0x55, 0x8B, 0xEC, 0x83, 0xE4, 0xF0, 0x83, 0xEC, 0x44, 0x53, 0x56 };
        hooked = HookStruggle(0x492B00, prologue, sizeof(prologue), reinterpret_cast<void*>(&HookMountHold),
                              reinterpret_cast<void**>(&g_mountHold), "licker mount hold");
    }
    return hooked;
}

bool EnsureStruggleHooks() {
    static bool hooked = false;
    if (!hooked) {
        const uint8_t mash[] = { 0x8B, 0x44, 0x24, 0x04, 0x53, 0x8B, 0x5C, 0x24, 0x10 };
        const uint8_t wiggle[] = { 0x51, 0x8B, 0x44, 0x24, 0x08, 0x53, 0x55, 0x56 };
        hooked = HookStruggle(0x366320, mash, sizeof(mash), reinterpret_cast<void*>(&HookMash),
                              reinterpret_cast<void**>(&g_mash), "struggle mash") &&
                 HookStruggle(0x3664A0, wiggle, sizeof(wiggle), reinterpret_cast<void*>(&HookWiggle),
                              reinterpret_cast<void**>(&g_wiggle), "struggle wiggle");
    }
    return hooked;
}
// Grace at the start of a grab (user, 2026-10-15): a dog holds the player 1.35 s before its first bite (5 grabs
// recorded), a Majini longer, the licker tongue drains at once; fast struggling during that window escapes without
// damage. While player 1 is held (P+0x10E0 0x80000000 / 0x84) with a struggle prompt shown (sActionButton manager 0:
// singleton + 0x40, slots +0x230 / +0x278: +4 shown, +0xC cActionButton, type +0x18 4 = mash, 6 = left/right), the
// game's own window is measured by its first damage (time since the hold began) and the player SubHealth refuses
// damage until that window times the slider (user: a multiplier, each enemy has its own window). The licker pounce
// has no game prompt: not concerned (its finish must still kill).
// Below x1 (harder, user): the grabbing enemy (owner +4 of the struggle cActionButton) runs faster until its first
// damage: unit time scale +0xFD4 (float, 1.0 set once by the uWork constructor RVA 0x7C2510 and only read afterwards,
// as a multiplier of the frame time, ~800 reads) = 1 / slider, its original value written back at the first damage, at
// the end of the hold or when the option is switched off. The enemy alone gave 1.02 s instead of 1.34 s at x0.5 (dog,
// 2026-10-15): the held player's animation counts too, so player 1 is sped up the same way.
std::atomic<bool> g_graceOn{ false };
std::atomic<float> g_graceFactor{ 2.0f };
std::atomic<DWORD> g_heldSince{ 0 };
std::atomic<DWORD> g_gameWindow{ 0 };  // ms, measured at the first damage of the grab (0 = not yet)
std::atomic<bool> g_strugglePrompt{ false };
uintptr_t g_spedEnemy = 0;  // render thread
float g_spedOriginal = 1.0f;
uintptr_t g_spedPlayer = 0;
float g_spedPlayerOriginal = 1.0f;

// Owner (+4) of the struggle prompt shown for player 1, 0 if none.
uintptr_t StrugglePromptOwner() {
    uintptr_t manager = 0;
    if (!mem::Read(reinterpret_cast<uintptr_t>(mem::Rva(0xDB1794)), manager) || !manager) return 0;
    for (uintptr_t slot : { manager + 0x40 + actors::Player1PromptOffset() + 0x230, manager + 0x40 + actors::Player1PromptOffset() + 0x278 }) {
        uint8_t shown = 0;
        uintptr_t button = 0, owner = 0;
        uint32_t type = 0;
        if (mem::Read(slot + 4, shown) && shown && mem::Read(slot + 0xC, button) && button && mem::Read(button + 0x18, type) &&
            (type == 4 || type == 6) && mem::Read(button + 4, owner))
            return owner ? owner : 1;
    }
    return 0;
}

void RestoreEnemySpeed() {
    if (g_spedPlayer) {
        if (g_spedPlayer == actors::Player(0)) mem::Write(g_spedPlayer + 0xFD4, g_spedPlayerOriginal);
        g_spedPlayer = 0;
    }
    if (!g_spedEnemy) return;
    for (uintptr_t enemy : actors::Enemies())
        if (enemy == g_spedEnemy) {
            mem::Write(enemy + 0xFD4, g_spedOriginal);
            break;
        }
    LOG("grab: enemy %08X back to speed %.2f", static_cast<unsigned>(g_spedEnemy), g_spedOriginal);
    g_spedEnemy = 0;
}

void SpeedUpGrabber(uintptr_t owner) {
    const float factor = g_graceFactor.load(std::memory_order_relaxed);
    if (g_spedEnemy || factor >= 1.0f || factor <= 0.05f || owner <= 1) return;
    for (uintptr_t enemy : actors::Enemies()) {
        if (enemy != owner && enemy != owner + 0x20) continue;
        float speed = 0;
        if (!mem::Read(enemy + 0xFD4, speed) || speed < 0.5f || speed > 2.0f) return;  // not the plain 1.0 expected
        g_spedEnemy = enemy;
        g_spedOriginal = speed;
        mem::Write(enemy + 0xFD4, speed / factor);
        const uintptr_t p1 = actors::Player(0);
        float own = 0;
        if (p1 && mem::Read(p1 + 0xFD4, own) && own >= 0.5f && own <= 2.0f) {
            g_spedPlayer = p1;
            g_spedPlayerOriginal = own;
            mem::Write(p1 + 0xFD4, own / factor);
        }
        LOG("grab: enemy %08X sped up x%.2f until its first damage", static_cast<unsigned>(enemy), 1.0f / factor);
        return;
    }
}

void TickGrabGrace() {
    const uintptr_t p1 = actors::Player(0);
    uint32_t action = 0;
    const bool held = actors::InGame() && p1 && mem::Read(p1 + 0x10E0, action) && (action == 0x80000000 || action == 0x84);
    if (!held) {
        g_heldSince = 0;
        g_gameWindow = 0;
        g_strugglePrompt = false;
        RestoreEnemySpeed();
        return;
    }
    if (!g_heldSince.load()) g_heldSince = GetTickCount() | 1;
    const uintptr_t owner = StrugglePromptOwner();
    g_strugglePrompt = owner != 0;
    if (g_gameWindow.load()) RestoreEnemySpeed();  // its first damage came
    else if (owner) SpeedUpGrabber(owner);
}

// "Désaisie au couteau": a knife to escape with - in hand (not the sheath's broken one), or in the sheath's highlighted place.
bool KnifeForGrabEscape(uintptr_t p) {
    if (IsKnifeItem(PlayerHeldItem(p))) return !KnifeUnusable(0);
    return KnifeSlotHoldsKnife(0) && !SheathKnifeBroken(0);
}

// A licker holding player 1 by its tongue from behind (user, 2026-11-15: "the licker's tongue grab from behind must have no knife escape:
// remove the knife prompt and any way out but the native one"): its TongueCatch with its body behind him.
bool LickerTongueFromBehind(uintptr_t holder, uintptr_t p1) {
    uintptr_t vtable = 0;
    uint32_t action = 0;
    float e[3]{}, p[3]{}, q[4]{};
    if (!holder || !p1 || !mem::Read(holder, vtable) || vtable != reinterpret_cast<uintptr_t>(mem::Rva(kLickerVtableRva)) ||
        !mem::Read(holder + 0x10E0, action) || !std::strstr(ActionNameOf(holder, action), "TongueCatch") ||
        !mem::SafeRead(reinterpret_cast<void*>(holder + 0x30), e, sizeof(e)) || !mem::SafeRead(reinterpret_cast<void*>(p1 + 0x30), p, sizeof(p)) ||
        !mem::SafeRead(reinterpret_cast<void*>(p1 + 0x40), q, sizeof(q)))
        return false;
    const float yaw = 2.0f * std::atan2(q[1], q[3]);
    return std::sin(yaw) * (e[0] - p[0]) + std::cos(yaw) * (e[2] - p[2]) < 0.0f;
}

// The attack key as player 1 really holds it (keyboard / mouse, his pad; the RE6 parry's reading).
bool AttackKeyHeld() {
    bool fire = RawButtonHeld(kFireButton, -1) || RawButtonHeld(kFireButton, Player1Pad());
    if (uint32_t mask = 0; PadHeldMask(mask)) fire = fire || (mask & 0x8000) != 0;
    return fire;
}

// The enemy owning player 1's struggle prompt (the owner or 0x20 before it, as SpeedUpGrabber), 0 if none known.
uintptr_t GrabberOf(uintptr_t owner) {
    if (owner <= 1) return 0;
    for (uintptr_t enemy : actors::Enemies())
        if (enemy == owner || enemy == owner + 0x20) return enemy;
    return 0;
}

void KnifeEscapeMade(const char* how) {
    const DWORD now = GetTickCount();
    g_knifeEscapedAt = now ? now : 1;
    g_knifeAskedAt = 0;
    RestoreEnemySpeed();  // "Délai avant les dégâts"'s speed-up given back: the escape may hold the grabber still (Mendez's)
    KnifeWearUnits(0, g_knifeEscapeWear.load(std::memory_order_relaxed), "knife grab escape");
    RequestKnifeGrabEscape(g_knifeHolder);
    LOG("knife grab escape: %s, Leon's knife escape asked (its grabber %08X)", how, static_cast<unsigned>(g_knifeHolder));
}

void TickKnifeEscape() {
    const uintptr_t p1 = game::IsSupported() && actors::InGame() ? actors::Player(0) : 0;
    const DWORD now = GetTickCount();
    const bool fire = p1 && GameInFront() && AttackKeyHeld();
    const bool press = fire && !g_knifePrevFire;
    g_knifePrevFire = fire;
    if (g_knifeWon.exchange(false)) KnifeEscapeMade("the game's struggle won");
    if (g_knifeAskedAt) {  // a press waiting for its escape
        g_knifePrompt = false;
        if (now - g_knifeAskedAt > 1000) {
            g_knifeWin = false;
            g_knifeAskedAt = 0;
            LOG("knife grab escape: no escape came within 1 s (given up)");
            return;
        }
        if (g_knifeKind < 0 || now - g_knifeHoldSince < kMinHoldMsOf[g_knifeKind]) return;
        uint32_t escape = 0;
        if (HolderOfPlayer1(g_knifeKind, &escape) != g_knifeHolder) {
            g_knifeAskedAt = 0;
            LOG("knife grab escape: the %s let go by itself", kHolderNames[g_knifeKind]);
            return;
        }
        if (!RequestEnemyAction(g_knifeHolder, escape)) return;  // asked again at the next tick
        if (g_struggle[g_knifeKind].licker == g_knifeHolder) g_struggle[g_knifeKind].freed = true;  // its own prompt gone
        KnifeEscapeMade(kHolderNames[g_knifeKind]);
        return;
    }
    uintptr_t holder = 0;
    int kind = -1;
    bool held = false;
    // On foot only, and only an enemy's hold (user, 2026-11-20: "the knife escape took the truck's turning QTEs for grabs: pressing attack
    // threw Chris off the truck, then put him back stuck in a grenade pose with rounds in hand, no way back to the turret" - logged: "a
    // struggle's 00000000", a struggle prompt with no grabber, in the truck's vehicle context).
    if (p1 && actors::OnFoot(p1) && g_knifeEscapeOn.load(std::memory_order_relaxed) && !(Player1Dying() && !DyingStruggleAllowed()) &&
        now - g_knifeEscapedAt.load() > 1500 && KnifeForGrabEscape(p1)) {
        for (int k = 0; k < kHolderKinds && !held; ++k)
            if (const uintptr_t h = HolderOfPlayer1(k)) {
                if (g_struggle[k].licker == h && g_struggle[k].freed) continue;  // its own escape made
                holder = h;
                kind = k;
                held = true;
            }
        // Not from a Majini's back hold (user, 2026-11-12: "I can use the knife escape in the back grabs, which should be impossible: only
        // from the front for the Majini").
        if (!held && !BackHolder(p1))
            if (const uintptr_t owner = StrugglePromptOwner()) {
                holder = GrabberOf(owner);
                held = holder && !LickerTongueFromBehind(holder, p1);  // only the game's struggle from behind; no grabber: no hold
                if (!held) holder = 0;
            }
    }
    if (holder != g_knifeHoldSeen) {
        g_knifeHoldSeen = holder;
        g_knifeHoldSince = now;
    }
    g_knifePrompt = held;
    if (!held || !press) return;
    g_knifeHolder = holder;
    g_knifeKind = kind;
    g_knifeAskedAt = now ? now : 1;
    g_knifePrompt = false;
    if (kind < 0) g_knifeWin = true;  // the game's struggle won at its next update (Struggle)
    uint32_t its = 0;
    if (holder) mem::Read(holder + 0x10E0, its);
    LOG("knife grab escape: attack pressed in the hold of %s %08X (its action %X %s)", kind >= 0 ? kHolderNames[kind] : "a struggle's",
        static_cast<unsigned>(holder), its, holder ? ActionNameOf(holder, its) : "");
}

// Its prompt, above the struggle's (user, 2026-11-12: at 64 % of the height it covered the game's struggle prompt, "slightly above it"; at
// 50 % "too high now, between the two").
void DrawKnifeEscape() {
    if (!g_knifePrompt.load(std::memory_order_relaxed)) return;
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    const ImVec2 screen = ImGui::GetIO().DisplaySize;
    const std::string text = i18n::Tr("Attaque : se libérer au couteau");
    const ImVec2 size = ImGui::CalcTextSize(text.c_str());
    const float width = size.x + 40;
    const ImVec2 box(screen.x * 0.5f - width * 0.5f, screen.y * 0.57f);
    dl->AddRectFilled(box, ImVec2(box.x + width, box.y + size.y + 20), IM_COL32(15, 10, 10, 210), 6);
    dl->AddRect(box, ImVec2(box.x + width, box.y + size.y + 20), IM_COL32(230, 200, 120, 255), 6, 0, 2.0f);
    dl->AddText(ImVec2(box.x + 20, box.y + 10), IM_COL32(255, 235, 190, 255), text.c_str());
}
}  // namespace

// ndesu_foot.cpp's grab (user, 2026-11-22: "two prompts, a classic struggle and a knife one"): its struggle gauge (< 0: none) and its knife
// prompt, drawn as the grabs' own (DrawStruggle / DrawKnifeEscape), set from the game thread.
std::atomic<float> g_ndesuGauge{ -1.0f };
std::atomic<bool> g_ndesuKnife{ false };

void DrawNdesuGrab() {
    const float gauge = g_ndesuGauge.load(std::memory_order_relaxed);
    if (gauge < 0.0f || GameTimeFactor() <= 0.0f) return;  // none in the pause (its time stopped there too)
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    const ImVec2 screen = ImGui::GetIO().DisplaySize;
    {
        const std::string text = i18n::Tr("Débats-toi !   ") + KeyName(kScanLeft) + "  /  " + KeyName(kScanRight) + i18n::Tr("   (gauche / droite)");
        const ImVec2 size = ImGui::CalcTextSize(text.c_str());
        const float width = size.x > 260 ? size.x + 40 : 300;
        const ImVec2 box(screen.x * 0.5f - width * 0.5f, screen.y * 0.72f);
        dl->AddRectFilled(box, ImVec2(box.x + width, box.y + size.y + 46), IM_COL32(15, 10, 10, 210), 6);
        dl->AddText(ImVec2(box.x + (width - size.x) * 0.5f, box.y + 10), IM_COL32(255, 230, 200, 255), text.c_str());
        const ImVec2 bar(box.x + 20, box.y + size.y + 20);
        const float barWidth = width - 40;
        dl->AddRectFilled(bar, ImVec2(bar.x + barWidth, bar.y + 14), IM_COL32(60, 40, 35, 255), 3);
        dl->AddRectFilled(bar, ImVec2(bar.x + barWidth * std::min(1.0f, gauge), bar.y + 14), IM_COL32(220, 70, 50, 255), 3);
    }
    if (g_ndesuKnife.load(std::memory_order_relaxed)) {
        const std::string text = i18n::Tr("Attaque : se libérer au couteau");
        const ImVec2 size = ImGui::CalcTextSize(text.c_str());
        const float width = size.x + 40;
        const ImVec2 box(screen.x * 0.5f - width * 0.5f, screen.y * 0.57f);
        dl->AddRectFilled(box, ImVec2(box.x + width, box.y + size.y + 20), IM_COL32(15, 10, 10, 210), 6);
        dl->AddRect(box, ImVec2(box.x + width, box.y + size.y + 20), IM_COL32(230, 200, 120, 255), 6, 0, 2.0f);
        dl->AddText(ImVec2(box.x + 20, box.y + 10), IM_COL32(255, 235, 190, 255), text.c_str());
    }
}

// ndesu_foot.cpp's grab: its prompts (gauge < 0: hidden), the struggle's presses this frame (the game's left / right buttons, the pad's left
// stick changing side, as TickEscape counts them), the attack key's press, a knife usable for its escape.
void SetNdesuGrabPrompts(float gauge, bool knife) {
    g_ndesuGauge.store(gauge, std::memory_order_relaxed);
    g_ndesuKnife.store(knife, std::memory_order_relaxed);
}
int GrabStrugglePresses() {
    static int stickSide = 0;
    const uintptr_t p1 = actors::Player(0);
    if (!p1 || !GameInFront()) return 0;
    uint8_t pad = 0;
    mem::Read(p1 + 0x2D9C, pad);
    int presses = 0;
    for (int button = 2; button <= 3; ++button)
        if (PadTriggered(button, pad)) ++presses;
    float x = 0.0f, y = 0.0f;
    hooks::PadLeftStick(x, y);
    const int side = x < -0.5f ? -1 : x > 0.5f ? 1 : 0;
    if (side && side != stickSide) ++presses;
    if (side) stickSide = side;
    return presses;
}
bool GrabAttackPressed() {
    static bool previous = false;
    const bool fire = GameInFront() && AttackKeyHeld();
    const bool press = fire && !previous;
    previous = fire;
    return press;
}
// As the other grabs' knife escape (user, 2026-11-22: the sheath's other places do not count - only the knife in hand or the highlighted
// place's).
bool GrabKnifeUsable() {
    const uintptr_t p1 = actors::Player(0);
    return p1 && KnifeForGrabEscape(p1);
}
// The grab's time: none in the pause menu, the game in the background or the inventory's stopped time (GameTimeFactor).
float GrabTimeFactor() { return GameTimeFactor(); }
// Research (user, 2026-11-22: "I cannot escape with the knife although I have one in the sheath"): what KnifeForGrabEscape saw.
void LogGrabKnife(const char* why) {
    const uintptr_t p1 = actors::Player(0);
    if (!p1) return;
    std::string places;
    for (int i = 0; i < SheathPlaceCount(); ++i) {
        char item[16];
        std::snprintf(item, sizeof(item), " %04X", SheathPlaceItem(0, i));
        places += item;
    }
    LOG("ndesu grab: knife %s: in hand %04X (knife %d), knife slot %04X (a knife %d, broken %d), highlighted place %d of%s -> usable %d", why,
        PlayerHeldItem(p1), IsKnifeItem(PlayerHeldItem(p1)) ? 1 : 0, KnifeSlotItem(0), KnifeSlotHoldsKnife(0) ? 1 : 0,
        SheathKnifeBroken(0) ? 1 : 0, SheathActivePlace(0), places.c_str(), KnifeForGrabEscape(p1) ? 1 : 0);
}

// "Désaisie au couteau" (its option in wesker_moves.cpp, beside "Désaisie façon RE4 (Leon)").
bool SetKnifeGrabEscape(bool on) {
    if (on && !EnsureStruggleHooks()) return false;
    static bool drawn = false;
    if (on && !drawn) {
        OnHud(HudKind::Prompt, DrawKnifeEscape);
        drawn = true;
    }
    g_knifeEscapeOn = on;
    if (!on) {
        g_knifePrompt = false;
        g_knifeWin = false;
        g_knifeAskedAt = 0;
    }
    return true;
}
void TickKnifeGrabEscape(float wear) {
    g_knifeEscapeWear.store(wear, std::memory_order_relaxed);
    TickKnifeEscape();
}
// The other escapes stand aside just after one (wesker_moves.cpp's RE4 front escape, combo.cpp's head flash, melee_tuning.cpp's back throw).
bool KnifeGrabEscapeRecent() {
    const DWORD at = g_knifeEscapedAt.load(std::memory_order_relaxed);
    return g_knifeAskedAt || (at && GetTickCount() - at < 2000);
}

const char* EnemyActionName(uintptr_t unit, uint32_t action) { return ActionNameOf(unit, action); }  // enemies.cpp

bool EnsureGrabStruggleHooks() { return EnsureStruggleHooks(); }

// action_log.cpp's enemy request hook: the Executioner or the axe man holding a player (AtkExecCatch 0x30, AtkHanging
// 0x18) asked by the game for a hit reaction Dmg 0x1D-0x1F (the release) gets the list's reaction instead. Not the
// trainer's own requests (a parry's reaction of its own list). The main game's Executioner (uEm20) lifts player 1 in
// AtkHanging 0x18 and a won struggle asks AtkHangingEscape 0x19 (its prompt's press, caller RVA 0x7C33EC; actions.log,
// user 2026-10-26: "even kneeling gives his hit reaction"): replaced too. If player 1 is still held a second later the
// game's escape is asked again and let through.
std::atomic<uintptr_t> g_releasedEnemy{ 0 };
std::atomic<DWORD> g_releasedTick{ 0 };
std::atomic<bool> g_letEscape{ false };

// action_log.cpp's enemy request hook, "Saisies mortelles en étant mourant": the Executioner's (or the axe man's) lift
// AtkHanging 0x18 asked while player 1 is dying (within 3 m of him) becomes its execution AtkExecCatch 0x30, with player
// 1 as the action's other unit (+0xC, the request's 3rd argument): the AI asks its actions with none, and the first
// version (the action alone) never took him - its ExecKill 0x31 came, game over without its animation (user,
// 2026-10-30). The main game's Executioner never chose ExecCatch itself in the logs (always the lift), the axe man did.
// Madness while player 1 is dying (user, 2026-10-30: the Executioner never tries to catch a dying player - logged: only
// Walk, Wait and AtkTate, 13 strikes in a row - "mets-le en état de madness, et le Majini tronçonneuse aussi", as the
// Ultimate Trainer's "Madness Butcher / Chainsaw"): within 4 m of him, the Executioner's attacks become its chained
// horizontal swings (cEm20ActAtkComboExtStart, which goes on into its Loop / End), the chainsaw Majini's (uEm22, vtable
// RVA 0xB75B20) its flailing (cEm22ActAtkRanbu, its rage after its second getup); the hit kills a dying player.
// The Ultimate Trainer's own "Madness": captured 2026-10-30 (UTSpy, its hooks now enabled at once), "Mad Butcher" writes
// 0x12 = cEm20ActAtkComboExtStart into the Executioner's current action (+0x10E0) once, 4.5 s after it is ticked (no
// chainsaw Majini on that map: "Mad Chainsaw" wrote nothing). "Bourreau en folie" / "Majini tronçonneuse en folie" do it
// the clean way, always: every attack asked becomes the madness one.
std::atomic<bool> g_madButcher{ false }, g_madChainsaw{ false };
// The madness from further (user, 2026-10-30: the chainsaw Majini "doit se coller d'abord", then "pour mad boucher
// pareil"): with "Majini tronçonneuse en folie" / "Bourreau en folie" a walk or run within the option's slider reach of
// player 1 becomes the madness too (the Executioner's -> its chained swings); "Saisies mortelles en étant mourant" uses
// the same reaches near a dying player 1.
std::atomic<float> g_madChainsawReach{ 600.0f }, g_madButcherReach{ 600.0f };  // cm
// Their chance (user, 2026-11-14: "a slider for mad chainsaw and mad butcher setting their chance of behaving mad, 100 % = the present
// behaviour"): each attack asked becomes the madness with this chance; an approach within reach rolls at most once every kMadRollMs per
// enemy (the AI asks its walk again and again: rolled each time, any chance would soon come to 100 %).
std::atomic<float> g_madButcherChance{ 100.0f }, g_madChainsawChance{ 100.0f };  // %
constexpr DWORD kMadRollMs = 3000;
struct MadRoll {
    uintptr_t enemy = 0;
    DWORD tick = 0;
};
MadRoll g_madRolls[16];  // game thread
std::atomic<uint32_t> g_madSeed{ 0x85EBCA6Bu };

bool MadRollDue(uintptr_t enemy) {
    const DWORD now = GetTickCount();
    MadRoll* slot = nullptr;
    for (MadRoll& r : g_madRolls) {
        if (r.enemy == enemy) {
            if (now - r.tick < kMadRollMs) return false;
            slot = &r;
            break;
        }
        if (!slot && (!r.enemy || now - r.tick > 60000)) slot = &r;
    }
    if (!slot) slot = &g_madRolls[now % std::size(g_madRolls)];
    slot->enemy = enemy;
    slot->tick = now ? now : 1;
    return true;
}

bool RollMadness(float chance) {
    uint32_t x = g_madSeed.load(std::memory_order_relaxed) ^ GetTickCount();
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    g_madSeed.store(x, std::memory_order_relaxed);
    return static_cast<float>(x % 10000) < chance * 100.0f;
}

// chance: the madness options' (%), 100 = always ("Saisies mortelles en étant mourant" too).
bool MadnessRequest(uintptr_t enemy, int* action, bool executioner, bool approach = false, float chance = 100.0f) {
    const char* asked = ActionNameOf(enemy, static_cast<uint32_t>(*action));
    const char* mad = nullptr;
    if (!executioner && approach && (std::strcmp(asked, "cEm22ActWalk") == 0 || std::strcmp(asked, "cEm22ActRun") == 0)) {
        mad = "cEm22ActAtkRanbu";
    } else if (executioner && approach &&
               (std::strcmp(asked, "cEm20ActWalk") == 0 || std::strcmp(asked, "cEm20ActRun") == 0)) {
        mad = "cEm20ActAtkComboExtStart";
    } else if (executioner) {
        if (std::strncmp(asked, "cEm20ActAtk", 11) != 0 || std::strstr(asked, "ComboExt") || std::strstr(asked, "Catch") ||
            std::strstr(asked, "Hanging") || std::strstr(asked, "Exec"))
            return false;
        mad = "cEm20ActAtkComboExtStart";
    } else {
        if (std::strncmp(asked, "cEm22ActAtk", 11) != 0 || std::strstr(asked, "Ranbu") || std::strstr(asked, "_PL") ||
            std::strstr(asked, "Cutting") || std::strstr(asked, "CutsDown"))
            return false;
        mad = "cEm22ActAtkRanbu";
    }
    const int index = ActionIndexOf(enemy, mad);
    if (index < 0) return false;
    if (chance < 100.0f) {
        const bool walking = std::strstr(asked, "ActWalk") || std::strstr(asked, "ActRun");
        if (walking && !MadRollDue(enemy)) return false;
        if (!RollMadness(chance)) {
            LOG("madness: %08X's %X (%s) left as it is (chance %.0f %%)", static_cast<unsigned>(enemy), *action, asked, chance);
            return false;
        }
    }
    LOG("madness: %08X's %X (%s) -> %X (%s)", static_cast<unsigned>(enemy), *action, asked, index, mad);
    *action = index;
    return true;
}

void FatalExecution(uintptr_t enemy, int* action, int* other) {
    const bool butcherMad = g_madButcher.load(std::memory_order_relaxed), chainsawMad = g_madChainsaw.load(std::memory_order_relaxed);
    const bool fatal = g_fatalGrabs.load(std::memory_order_relaxed);
    if (!butcherMad && !chainsawMad && !fatal) return;
    const uintptr_t base = reinterpret_cast<uintptr_t>(mem::Base());
    const uintptr_t p1 = actors::Player(0);
    uintptr_t vtable = 0;
    float e[3]{}, p[3]{};
    if (!p1 || !mem::Read(enemy, vtable)) return;
    const bool executioner = vtable == base + 0xB748A8 || vtable == base + kHangerVtableRva;
    const bool chainsaw = vtable == base + 0xB75B20;
    if ((executioner && butcherMad) || (chainsaw && chainsawMad)) {  // the madness options, with their chance
        bool inReach = false;
        if (mem::SafeRead(reinterpret_cast<void*>(enemy + 0x30), e, sizeof(e)) &&
            mem::SafeRead(reinterpret_cast<void*>(p1 + 0x30), p, sizeof(p))) {
            const float reach = (executioner ? g_madButcherReach : g_madChainsawReach).load(std::memory_order_relaxed);
            inReach = (e[0] - p[0]) * (e[0] - p[0]) + (e[2] - p[2]) * (e[2] - p[2]) < reach * reach;
        }
        const float chance = (executioner ? g_madButcherChance : g_madChainsawChance).load(std::memory_order_relaxed);
        // Not mad this time: a dying player 1 still meets "Saisies mortelles en étant mourant" below.
        if (MadnessRequest(enemy, action, executioner, inReach, chance) || chance >= 100.0f) return;
    }
    if (!fatal || !Player1Dying()) return;
    if ((!executioner && !chainsaw) || !mem::SafeRead(reinterpret_cast<void*>(enemy + 0x30), e, sizeof(e)) ||
        !mem::SafeRead(reinterpret_cast<void*>(p1 + 0x30), p, sizeof(p)))
        return;
    const float distance2 = (e[0] - p[0]) * (e[0] - p[0]) + (e[2] - p[2]) * (e[2] - p[2]);
    if (executioner && *action == static_cast<int>(kHanging) && distance2 < 300.0f * 300.0f) {
        LOG("fatal grab: %08X's lift %X while player 1 is dying -> its execution %X on him (other was %08X)",
            static_cast<unsigned>(enemy), *action, kExecCatch, static_cast<unsigned>(*other));
        *action = static_cast<int>(kExecCatch);
        *other = static_cast<int>(p1);
        return;
    }
    const float reach = (executioner ? g_madButcherReach : g_madChainsawReach).load(std::memory_order_relaxed);
    MadnessRequest(enemy, action, executioner, distance2 < reach * reach);
}

// "Ruées des Majini plus fréquentes" (user, 2026-11-12: "an option that raises the rush attacks' percentage"; the RE6 parry sweeps the
// rushes): a Majini's attack asked by the game (its AI: the caller in the game's code, not the trainer's own requests) becomes its rush
// with the slider's chance - AtkOneHand 0x30 -> AtkDashOneHand 0x31, AtkBothHand 0x36 -> AtkDashBothHand 0x37, AtkStunRod 0x32 ->
// AtkDashStunRod 0x33, Catch 0x97 -> DashCatch 0x98 (uEm10's table, read live 2026-11-12, by their class names) - and its walk or run
// (Walk 0x02, Run 0x06) towards its target (a player) from where the rush can hit (kDashFrom.., kDashCatchFrom..) becomes the rush of what it holds (a melee weapon: AtkDashOneHand;
// nothing: DashCatch), one roll per Majini every kRushRollMs.
std::atomic<bool> g_moreRushes{ false };
std::atomic<float> g_rushChance{ 50.0f };  // %
// Where each kind of rush may start (cm from its target; measured 2026-11-12, user: "sometimes they start it too close and run through me
// while they finish it"): a weapon's dash runs about 5.5 m in 2.1 s before its swing can hit (started at 1.2 / 2.6 / 3.1 m it went
// through the player; from 4 to 8 m its swing came 1.8-2.3 m from him); the dash grab DashCatch opens its grab after 0.6 s and
// 20-70 cm (it caught from 1.7 m, missed from 2.5 and 3.2 m).
constexpr float kDashFrom = 400.0f, kDashTo = 750.0f;
constexpr float kDashCatchFrom = 130.0f, kDashCatchTo = 230.0f;
constexpr DWORD kRushRollMs = 3000;
constexpr float kRushFacing = 1.0472f;  // 60 degrees: an approach becomes a rush only when it already faces its target
struct RushRoll {
    uintptr_t enemy = 0;
    DWORD tick = 0;
};
RushRoll g_rushRolls[32];  // game thread

// Where each Majini's rush began (any rush asked, the game's or the trainer's): parry.cpp's sweep is for a Majini that really rushed (user,
// 2026-11-12: "the sweep takes every grab for a rush: a grab without a rush must get the normal counter").
struct RushStart {
    uintptr_t enemy = 0;
    float x = 0.0f, z = 0.0f;
    DWORD tick = 0;
};
RushStart g_rushStarts[32];

void NoteRushStart(uintptr_t enemy) {
    float e[3]{};
    if (!mem::SafeRead(reinterpret_cast<void*>(enemy + 0x30), e, sizeof(e))) return;
    RushStart* slot = nullptr;
    for (RushStart& r : g_rushStarts)
        if (r.enemy == enemy) {
            slot = &r;
            break;
        }
    if (!slot) {
        slot = &g_rushStarts[0];
        for (RushStart& r : g_rushStarts)
            if (r.tick < slot->tick) slot = &r;
    }
    slot->enemy = enemy;
    slot->x = e[0];
    slot->z = e[2];
    slot->tick = GetTickCount() | 1;
}
std::atomic<uint32_t> g_rushSeed{ 0x9E3779B9u };

bool RollRush() {
    uint32_t x = g_rushSeed.load(std::memory_order_relaxed) ^ GetTickCount();
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    g_rushSeed.store(x, std::memory_order_relaxed);
    return static_cast<float>(x % 10000) < g_rushChance.load(std::memory_order_relaxed) * 100.0f;
}

// Its approach rolled at most once every kRushRollMs.
bool RushRollDue(uintptr_t enemy) {
    const DWORD now = GetTickCount();
    RushRoll* slot = nullptr;
    for (RushRoll& r : g_rushRolls) {
        if (r.enemy == enemy) {
            if (now - r.tick < kRushRollMs) return false;
            slot = &r;
            break;
        }
        if (!slot && (!r.enemy || now - r.tick > 60000)) slot = &r;
    }
    if (!slot) slot = &g_rushRolls[now % std::size(g_rushRolls)];
    slot->enemy = enemy;
    slot->tick = now ? now : 1;
    return true;
}

// wesker_moves.cpp: how far a Majini went since its rush began (true when its start is not known: as before).
bool RushTravelled(uintptr_t enemy, float cm) {
    for (const RushStart& r : g_rushStarts)
        if (r.enemy == enemy && GetTickCount() - r.tick < 8000) {
            float e[3]{};
            if (!mem::SafeRead(reinterpret_cast<void*>(enemy + 0x30), e, sizeof(e))) return true;
            return std::hypot(e[0] - r.x, e[2] - r.z) >= cm;
        }
    return true;
}

bool IsRushName(const char* name) { return std::strstr(name, "Dash") != nullptr || std::strcmp(name, "cEm10ActAtkShieldTackle") == 0; }

void MajiniRushRequestCore(uintptr_t enemy, int* action, uintptr_t caller);

// "Attente des ennemis avant d'attaquer" at 0 % (user, 2026-11-12: "at 0 % they still do not attack: sometimes they side-step or back off
// instead of attacking me, unlike the original RE4: force their attack when I am in reach rather than shortening the wait"): each enemy's
// own melee attack, learned from its AI's requests (the last one, the farthest it asked one from), or for a Majini what it holds (a melee
// weapon: AtkOneHand, nothing: Catch); asked when it waits, walks, side-steps or backs off with its target (a player) in that reach.
struct LearnedAttack {
    uintptr_t key = 0;  // the unit, or its class's vtable
    int action = -1;
    float reach = 0.0f;
    DWORD tick = 0;
};
LearnedAttack g_unitAttacks[64], g_classAttacks[16];
// A Majini's plaga attacks (user, 2026-11-15: "even the parasite waits a lot, it neither eats nor hits me"): the last one its own AI asked,
// per unit only (forcing a plaga attack the unit had never asked crashed the game twice: AtkPlagaSmash on Majini that could not play it),
// the eating one by its start (EatStart / EatBackStart: its Eat follows by itself).
LearnedAttack g_unitPlagaAttacks[32];
uintptr_t g_plagaUnits[32] = {};  // units that asked a plaga action (it came out): never forced (game thread writes, render reads)

bool PlagaUnit(uintptr_t unit) {
    for (uintptr_t u : g_plagaUnits)
        if (u == unit) return true;
    return false;
}

// The plaga B (cEm10ActDmgAppearPlagaB: the jaw that headbutts AtkPlagaHead and bites AtkPlagaEatStart / EatBackStart; user, 2026-11-16:
// "the eating parasite can no longer eat me, it only headbutts from afar: make it alternate the headbutt and the bite" - its AI's first
// attack, the headbutt, was forced again at once each time, its AI never chose the bite): both its attacks in turn (TickForcedAttacks).
uintptr_t g_plagaBUnits[32] = {};  // game thread writes, render reads

bool PlagaBUnit(uintptr_t unit) {
    for (uintptr_t u : g_plagaBUnits)
        if (u == unit) return true;
    return false;
}
constexpr float kPlagaHeadReach = 250.0f;  // its AI's headbutts: up to 2.5 m (logged)
constexpr float kPlagaBiteReach = 200.0f;  // its AI's bites: 1.5-2.1 m (logged)

bool MeleeAttackName(const char* n) {
    if (!std::strstr(n, "Atk") && !std::strstr(n, "Catch")) return false;
    // Not the plaga's (user, 2026-11-12, two game crashes in re5dx9+0x818C23, each right after a forced AtkPlagaSmash 0x63 on a Majini
    // waiting or walking: its plaga's attacks asked out of the plaga's own state).
    static const char* const kNot[] = { "Gun", "Bow", "Throw", "Bomb", "Fire", "Dash", "Tackle", "Hanging", "Escape", "Wait", "Reload", "Ride", "Peep",
                                        "Plaga" };
    for (const char* w : kNot)
        if (std::strstr(n, w)) return false;
    return true;
}

void LearnAttack(LearnedAttack* table, size_t n, uintptr_t key, int action, float reach) {
    LearnedAttack* slot = nullptr;
    for (size_t k = 0; k < n; ++k)
        if (table[k].key == key) {
            slot = &table[k];
            break;
        }
    if (!slot) {
        slot = &table[0];
        for (size_t k = 0; k < n; ++k)
            if (table[k].tick < slot->tick) slot = &table[k];
        *slot = {};
        slot->key = key;
    }
    slot->action = action;
    slot->reach = std::max(slot->reach, std::min(reach, 300.0f));
    slot->tick = GetTickCount() | 1;
}

const LearnedAttack* FindAttack(const LearnedAttack* table, size_t n, uintptr_t key) {
    for (size_t k = 0; k < n; ++k)
        if (table[k].key == key && table[k].action >= 0) return &table[k];
    return nullptr;
}

bool TargetPlace(uintptr_t enemy, uintptr_t& target, float (&e)[3], float (&t)[3]) {
    return mem::Read(enemy + 0x1BA4, target) && target && actors::PlayerIndex(target) >= 0 &&
           mem::SafeRead(reinterpret_cast<void*>(enemy + 0x30), e, sizeof(e)) &&
           mem::SafeRead(reinterpret_cast<void*>(target + 0x30), t, sizeof(t));
}

void NoteEnemyAttack(uintptr_t enemy, int action, uintptr_t caller) {
    const uintptr_t base = reinterpret_cast<uintptr_t>(mem::Base());
    if (caller < base || caller >= base + 0x1000000) return;  // its AI's, not the trainer's
    const char* name = ActionNameOf(enemy, static_cast<uint32_t>(action));
    if (std::strstr(name, "Plaga")) {  // its plaga out (DmgAppearPlaga, AtkPlaga...): only its own plaga attacks forced from now on
        if (!PlagaUnit(enemy)) {
            static int next = 0;
            LOG("forced attack: %s %08X has its plaga out (its %X %s)", UnitClassName(enemy) ? UnitClassName(enemy) : "?",
                static_cast<unsigned>(enemy), action, name);
            g_plagaUnits[next] = enemy;
            next = (next + 1) % static_cast<int>(std::size(g_plagaUnits));
        }
        // Its appearance, or a bite of its own (only the jaw bites: a plaga out before a reload of the trainer was never seen appearing).
        if ((std::strcmp(name, "cEm10ActDmgAppearPlagaB") == 0 || std::strncmp(name, "cEm10ActAtkPlagaEat", 19) == 0) && !PlagaBUnit(enemy)) {
            static int nextB = 0;
            g_plagaBUnits[nextB] = enemy;
            nextB = (nextB + 1) % static_cast<int>(std::size(g_plagaBUnits));
        }
        uintptr_t target = 0;
        float e[3]{}, t[3]{};
        if (std::strncmp(name, "cEm10ActAtkPlaga", 16) == 0 && std::strcmp(name, "cEm10ActAtkPlagaEat") != 0 &&
            TargetPlace(enemy, target, e, t)) {
            const float d = std::hypot(t[0] - e[0], t[2] - e[2]);
            if (d <= 400.0f) LearnAttack(g_unitPlagaAttacks, std::size(g_unitPlagaAttacks), enemy, action, d);
        }
        return;
    }
    uintptr_t target = 0, vtable = 0;
    float e[3]{}, t[3]{};
    // Research (2026-11-16, the forced leaps stuck from 5.5-6 m): the distances a licker attacks from by itself.
    if (std::strncmp(name, "cEm32ActAtk", 11) == 0 && TargetPlace(enemy, target, e, t))
        LOG("forced attack research: licker %08X's own %s at %.0f cm, %.0f cm above", static_cast<unsigned>(enemy), name,
            std::hypot(t[0] - e[0], t[2] - e[2]), e[1] - t[1]);
    if (!MeleeAttackName(name) || !TargetPlace(enemy, target, e, t) || !mem::Read(enemy, vtable)) return;
    const float d = std::hypot(t[0] - e[0], t[2] - e[2]);
    if (d > 400.0f) return;
    LearnAttack(g_unitAttacks, std::size(g_unitAttacks), enemy, action, d);
    LearnAttack(g_classAttacks, std::size(g_classAttacks), vtable, action, d);
}

// Its free moments, whatever its AI is about to decide (user: "force the attack in reach, without waiting for it to decide to move"): waiting,
// walking, running, turning on the spot, finding the player, side steps, backing off. Not its jumps, climbs, sitting or wall covers.
bool PassiveName(const char* n) {
    if (std::strstr(n, "Sit") || std::strstr(n, "Wall") || std::strstr(n, "Gun") || std::strstr(n, "Atk")) return false;
    return std::strstr(n, "Wait") || std::strstr(n, "SideStep") || std::strstr(n, "BackStep") || std::strstr(n, "Para_") ||
           std::strstr(n, "Walk") || std::strstr(n, "Run") || std::strstr(n, "Turn") || std::strstr(n, "Rotate") ||
           std::strstr(n, "Find") || (std::strlen(n) >= 7 && std::strcmp(n + std::strlen(n) - 7, "ActBack") == 0);
}

// The unit's RequestAction (vtable +0xDC), as wesker_moves.cpp's RequestEnemy.
bool CallEnemyRequest(uintptr_t fn, uintptr_t e, int action, uintptr_t other) {
    using RequestFn = bool(__fastcall*)(void* self, void* edx, int action, int a, uintptr_t b, int c, int d);
    __try {
        return reinterpret_cast<RequestFn>(fn)(reinterpret_cast<void*>(e), nullptr, action, 1, other, -1, 0);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// enemies.cpp, every frame at 0 %.
void TickForcedAttacks() {
    struct Asked {
        uintptr_t enemy = 0;
        DWORD tick = 0;
        DWORD caught = 0;  // its last forced grab: none again for 3 s (not grabbed again the moment he is free)
        int turn = 0;      // the Executioner's next attack in kExecutionerTurns, a licker's next far one (tongue / leap)
        uint32_t askedAction = 0;  // research: the attack asked, checked taken (askedAt: when; 0 = nothing to check)
        DWORD askedAt = 0, toldAt = 0;
    };
    // The Executioner and the axe man (user, 2026-11-14: "the option that stops the enemies waiting makes him attack like a mad
    // Executioner, so he never grabs: make him alternate between these 3 attacks, the grab, the madness, the downward strike"; its learned
    // attack was the madness, the madness options turning its attacks): their forced attack in turn, each within its reach (cm; the grab's
    // shorter), the next one after each accepted.
    struct Turn {
        const char* name;
        float reach;  // 0: the learned one
    };
    static constexpr Turn kExecutionerTurns[] = { { "cEm20ActAtkCatch", 180.0f }, { "cEm20ActAtkComboExtStart", 0.0f },
                                                  { "cEm20ActAtkTate", 0.0f } };
    // The lickers (user, 2026-11-15: "no waiting makes the lickers buggy: they have a jump attack they do without a target, as the Majini's
    // rush before its fix; force the tongue, the leap that grabs from afar and the claw at close range, and ignore the jump completely"):
    // the claw within kLickerClaw cm, beyond it the tongue and the leaping grab in turn (each only within its reach); never their other
    // attacks. By class name: the tongue's attack is the action holding "Tongue" that is not its catch or release (the table logged once).
    // The leap no farther than 4.5 m (user, 2026-11-16: "frozen in the air, then unfrozen" - logged: forced leaps from 5.5 and 6 m, on his
    // level, stuck at their frame 0.3 for 4.3 and 5 s; the ones from 3.7-5 m played).
    constexpr float kLickerClaw = 170.0f, kLickerTongueReach = 450.0f, kLickerLeapFrom = 250.0f, kLickerLeapReach = 450.0f;
    constexpr float kLickerLevel = 80.0f;  // its tongue and leap: its target within this height (cm)
    static Asked asked[64];
    static std::vector<std::string> logged;
    const DWORD now = GetTickCount();
    for (uintptr_t e : actors::Enemies()) {
        uint32_t current = 0;
        uintptr_t target = 0, vtable = 0;
        float ep[3]{}, tp[3]{};
        if (!mem::Read(e + 0x10E0, current) || !mem::Read(e, vtable) || !TargetPlace(e, target, ep, tp)) continue;
        // Never a dead one (user, 2026-11-16: an invisible licker clawed and grabbed him: killed at 0 health, its AI back; wesker_moves.cpp
        // TickLeapZombies sends it to its death).
        int16_t health = 0;
        if (!mem::Read(e + 0x1364, health) || health <= 0) continue;
        if (EscapeCooldown(e)) continue;  // just out of a knife escape: its own pace (user, 2026-11-16)
        const char* name = ActionNameOf(e, current);
        // Research (2026-11-16, the leap hung in the air): a licker's leap still under its frame 3 after a second, once per leap.
        if (std::strcmp(name, "cEm32ActAtkMount") == 0) {
            struct Leap {
                uintptr_t unit;
                DWORD since;
                bool told;
            };
            static Leap leaps[16]{};
            float frame = 0.0f;
            mem::Read(e + 0x398, frame);
            Leap* l = nullptr;
            for (Leap& x : leaps)
                if (x.unit == e) l = &x;
            if (!l) {
                l = &leaps[0];
                for (Leap& x : leaps)
                    if (x.since < l->since) l = &x;
                *l = { e, now ? now : 1, false };
            }
            if (frame >= 3.0f) {
                l->since = now ? now : 1;
                l->told = false;
            } else if (!l->told && now - l->since > 1000) {
                l->told = true;
                LOG("forced attack research: licker %08X's leap stuck at its frame %.1f for %u ms, %.0f cm from its target, %.0f cm above",
                    static_cast<unsigned>(e), frame, static_cast<unsigned>(now - l->since), std::hypot(tp[0] - ep[0], tp[2] - ep[2]),
                    ep[1] - tp[1]);
            }
        }
        {  // research: each enemy kind's action table, once
            static std::vector<uintptr_t> dumped;
            uint32_t count = 0;
            if (std::find(dumped.begin(), dumped.end(), vtable) == dumped.end() && dumped.size() < 32 && mem::Read(e + 0x10D0, count) &&
                count && count < 0x200) {
                dumped.push_back(vtable);
                std::string all;
                for (uint32_t k = 0; k < count; ++k) {
                    char one[96];
                    std::snprintf(one, sizeof(one), " %X %s", k, ActionNameOf(e, k));
                    all += one;
                }
                LOG("forced attack research: %s's actions:%s", UnitClassName(e) ? UnitClassName(e) : "?", all.c_str());
            }
        }
        // Research (user, 2026-11-15: "the military still wait a lot, even when I stand against them"): a forced attack the game did not
        // take within 0.3 s (its action still another), once every 3 s per enemy.
        for (Asked& a : asked) {
            if (a.enemy != e || !a.askedAt || now - a.askedAt < 300) continue;
            if (current != a.askedAction && now - a.toldAt > 3000) {
                a.toldAt = now | 1;
                LOG("forced attack research: %s %08X asked %X %s %u ms ago, now in %X %s at %.0f cm", UnitClassName(e) ? UnitClassName(e) : "?",
                    static_cast<unsigned>(e), a.askedAction, ActionNameOf(e, a.askedAction), static_cast<unsigned>(now - a.askedAt), current,
                    name[0] ? name : "(no name)", std::hypot(tp[0] - ep[0], tp[2] - ep[2]));
            }
            a.askedAt = 0;
        }
        // Research (user, 2026-11-15: "the military Majini with stun rods wait a lot before attacking, unlike the villagers at 0 %"): the
        // actions near the player that are not forced, each name once.
        if (!PassiveName(name) && !std::strstr(name, "Dmg") && !std::strstr(name, "Dead") &&
            std::hypot(tp[0] - ep[0], tp[2] - ep[2]) < 400.0f) {
            static std::vector<std::string> seen;
            const std::string key = std::string(UnitClassName(e) ? UnitClassName(e) : "?") + " " + name + (name[0] ? "" : std::to_string(current));
            if (seen.size() < 64 && std::find(seen.begin(), seen.end(), key) == seen.end()) {
                seen.push_back(key);
                uint32_t count = 0;
                mem::Read(e + 0x10D0, count);
                LOG("forced attack research: %s %08X in %X %s (of %u) at %.0f cm: not forced (not a free moment)",
                    UnitClassName(e) ? UnitClassName(e) : "?", static_cast<unsigned>(e), current, name[0] ? name : "(no name)", count,
                    std::hypot(tp[0] - ep[0], tp[2] - ep[2]));
            }
        }
        // The nearest player rather than only its target (user, 2026-11-15: "they wait a lot, even when I stand against them": a Majini
        // aiming at the partner never attacked Chris beside it), not a player "Ne pas attaquer" spares (+0x1BB4).
        for (int i = 0; i < 2; ++i) {
            const uintptr_t pl = actors::Player(i);
            float pp[3]{}, spared = 0.0f;
            if (!pl || pl == target || !mem::SafeRead(reinterpret_cast<void*>(pl + 0x30), pp, sizeof(pp)) ||
                (mem::Read(pl + 0x1BB4, spared) && spared > 0.0f) || std::fabs(ep[1] - pp[1]) > 150.0f ||
                std::hypot(pp[0] - ep[0], pp[2] - ep[2]) >= std::hypot(tp[0] - ep[0], tp[2] - ep[2]))
                continue;
            target = pl;
            std::memcpy(tp, pp, sizeof(tp));
        }
        if (!PassiveName(name) || std::fabs(ep[1] - tp[1]) > 150.0f) continue;
        const float d = std::hypot(tp[0] - ep[0], tp[2] - ep[2]);
        int attack = -1;
        float reach = 0.0f;
        const bool majini = std::strncmp(name, "cEm10Act", 8) == 0;
        // Its soft parasite out (+0x1F9C, the uEm0d sub-unit): the parasite attacks, the body is left alone (user, 2026-11-12: "it makes
        // the Majini grab instead of the parasite attacking: I am stuck in a loop").
        uintptr_t parasite = 0;
        const bool plagaOut = PlagaUnit(e) || (majini && mem::Read(e + 0x1F9C, parasite) && parasite);
        const bool plagaB = plagaOut && PlagaBUnit(e);
        // Its plaga's attacks only from the plaga's own stances (its Para_R / Para_L waits, a plaga action), as its AI asks them (2026-11-19:
        // the game crashed in re5dx9+0x818C23 0.3 s after an AtkPlagaSmash forced from cEm10ActWalk on a Majini whose plaga had come out
        // before a knock-down - forced from its Para_R the same attack had played).
        if (plagaOut && !std::strstr(name, "Para") && !std::strstr(name, "Plaga")) continue;
        if (plagaB) {  // the headbutt and the bite in turn (below)
            attack = 0;
            reach = kPlagaHeadReach;
        } else if (plagaOut) {  // its plaga out: only a plaga attack its own AI asked (g_unitPlagaAttacks), else left alone
            const LearnedAttack* a = FindAttack(g_unitPlagaAttacks, std::size(g_unitPlagaAttacks), e);
            if (!a || d > std::max(a->reach, 150.0f) + 10.0f) continue;
            attack = a->action;
            reach = std::max(a->reach, 150.0f);
        }
        const bool executioner = ExecutionerLike(e);
        const bool licker = vtable == reinterpret_cast<uintptr_t>(mem::Rva(kLickerVtableRva));
        if (plagaOut) {
            // chosen above
        } else if (licker) {
            attack = 0;  // chosen below by its distance
            reach = kLickerLeapReach;
        } else if (executioner) {  // the learned reach (its AI's attacks), the turn's attack below
            const LearnedAttack* a = FindAttack(g_unitAttacks, std::size(g_unitAttacks), e);
            if (!a) a = FindAttack(g_classAttacks, std::size(g_classAttacks), vtable);
            reach = a ? std::max(a->reach, 200.0f) : 250.0f;
            attack = 0;
        } else if (const LearnedAttack* a = FindAttack(g_unitAttacks, std::size(g_unitAttacks), e)) {
            attack = a->action;
            reach = a->reach;
        } else if (majini) {
            uintptr_t weapon = 0;
            const char* held = mem::Read(e + 0x1B6C, weapon) && weapon ? UnitClassName(weapon) : nullptr;
            static const char* const kMelee[] = { "uWp50", "uWp51", "uWp55", "uWp5a", "uWp69", "uWp72", "uWp73" };
            bool melee = false;
            for (const char* w : kMelee) melee = melee || (held && std::strcmp(held, w) == 0);
            // The soldiers' stun rod uWp65 (user, 2026-11-16: "the military still wait a lot, much less aggressive than the villagers":
            // taken for a gun, a soldier was forced only once its own AI had attacked; logged: no stun rod attack forced in a whole fight).
            const bool stunRod = held && std::strcmp(held, "uWp65") == 0;
            if (held && !melee && !stunRod) continue;  // a gun, a torch, dynamite...: its own attacks
            attack = ActionIndexOf(e, stunRod ? "cEm10ActAtkStunRod" : melee ? "cEm10ActAtkOneHand" : "cEm10ActCatch");
            reach = stunRod ? 200.0f : melee ? 170.0f : 130.0f;
        } else if (const LearnedAttack* a = FindAttack(g_classAttacks, std::size(g_classAttacks), vtable)) {
            attack = a->action;
            reach = a->reach;
        }
        // An unarmed Majini (user, 2026-11-19: "forcing the attacks makes the bare-handed ones sometimes attack as if they had something in
        // hand - nothing happens, the weapon makes the damage; force them to grab or to give the kicks they give when one grabs you from
        // behind"): its grab or its kick only, in turn (a learned AtkOneHand stays after a weapon steal).
        if (majini && !plagaOut && attack >= 0) {
            uintptr_t weapon = 0;
            const char* chosen = ActionNameOf(e, static_cast<uint32_t>(attack));
            if ((!mem::Read(e + 0x1B6C, weapon) || !weapon) && !std::strstr(chosen, "Catch") && !std::strstr(chosen, "AtkKick")) {
                const int grab = ActionIndexOf(e, "cEm10ActCatch"), kick = ActionIndexOf(e, "cEm10ActAtkKick");
                const bool kickTurn = ((GetTickCount() / 1500) & 1) != 0;
                attack = kickTurn && kick >= 0 ? kick : grab >= 0 ? grab : kick;
                reach = 130.0f;
            }
        }
        Asked* slot = nullptr;
        for (Asked& a : asked)
            if (a.enemy == e) {
                slot = &a;
                break;
            }
        // A plaga of an unknown kind: a forced attack, then one its own AI chooses, in turn (its own bite makes it a plaga B; forced at
        // once each time, the headbutt it chose first left its AI no other choice - user, 2026-11-16).
        if (plagaOut && !plagaB && slot && slot->askedAt) {
            const LearnedAttack* a = FindAttack(g_unitPlagaAttacks, std::size(g_unitPlagaAttacks), e);
            if (a && static_cast<int32_t>(a->tick - slot->askedAt) < 0) continue;
        }
        if (executioner) {  // its turn's attack (one it lacks: the next)
            attack = -1;
            const int first = slot ? slot->turn : 0;
            for (int k = 0; k < static_cast<int>(std::size(kExecutionerTurns)) && attack < 0; ++k) {
                const Turn& t = kExecutionerTurns[(first + k) % std::size(kExecutionerTurns)];
                attack = ActionIndexOf(e, t.name);
                if (attack >= 0) {
                    if (t.reach > 0.0f) reach = t.reach;
                    if (slot) slot->turn = (first + k) % static_cast<int>(std::size(kExecutionerTurns));
                }
            }
        }
        int plagaBite = -1;
        if (plagaB) {  // odd turns the bite (from the front, or from behind as its AI does), even ones the headbutt; each within its reach
            float q[4]{};
            const bool behind = mem::SafeRead(reinterpret_cast<void*>(e + 0x40), q, sizeof(q)) && [&] {
                float off = 2.0f * std::atan2(q[1], q[3]) - std::atan2(tp[0] - ep[0], tp[2] - ep[2]);
                while (off > 3.14159265f) off -= 6.2831853f;
                while (off < -3.14159265f) off += 6.2831853f;
                return std::fabs(off) > 1.5708f;
            }();
            const int head = ActionIndexOf(e, "cEm10ActAtkPlagaHead");
            int bite = ActionIndexOf(e, behind ? "cEm10ActAtkPlagaEatBackStart" : "cEm10ActAtkPlagaEatStart");
            if (bite < 0) bite = ActionIndexOf(e, "cEm10ActAtkPlagaEatStart");
            const bool biteTurn = slot && (slot->turn & 1);
            attack = biteTurn ? (bite >= 0 && d <= kPlagaBiteReach ? bite : -1) : (head >= 0 && d <= kPlagaHeadReach ? head : -1);
            if (attack < 0) continue;
            reach = biteTurn ? kPlagaBiteReach : kPlagaHeadReach;
            plagaBite = biteTurn ? bite : -1;
        }
        if (licker) {
            static bool listed = false;  // its action table, once (the names below to check)
            uint32_t count = 0;
            mem::Read(e + 0x10D0, count);
            if (count > 0x80) count = 0;
            if (!listed && count) {
                listed = true;
                std::string all;
                for (uint32_t k = 0; k < count; ++k) {
                    char one[96];
                    std::snprintf(one, sizeof(one), " %X %s", k, ActionNameOf(e, k));
                    all += one;
                }
                LOG("forced attack: the licker's actions:%s", all.c_str());
            }
            int tongue = -1;
            for (uint32_t k = 0; k < count && tongue < 0; ++k) {
                const char* n = ActionNameOf(e, k);
                if (std::strstr(n, "Tongue") && std::strstr(n, "Atk") && !std::strstr(n, "Catch") && !std::strstr(n, "Release"))
                    tongue = static_cast<int>(k);
            }
            const int claw = ActionIndexOf(e, "cEm32ActAtkScratch"), leap = ActionIndexOf(e, "cEm32ActAtkMount");
            attack = -1;
            // Its far attacks only on its target's level (user, 2026-11-16: "frozen after a leap, and when it unfroze it grabbed me" -
            // sampled: a leap forced from 6 m off a ledge 1.5 m above him hung in the air, its frame 0.6-1.1 for 1.3 s, until he walked
            // under it and it grabbed him).
            const bool level = std::fabs(ep[1] - tp[1]) < kLickerLevel;
            if (d <= kLickerClaw) {
                attack = claw;
            } else if (level) {
                const bool tongueOk = tongue >= 0 && d <= kLickerTongueReach, leapOk = leap >= 0 && d >= kLickerLeapFrom && d <= kLickerLeapReach;
                const bool leapTurn = slot && (slot->turn & 1);
                attack = tongueOk && (!leapOk || !leapTurn) ? tongue : leapOk ? leap : -1;
            }
            if (attack < 0) continue;
            reach = attack == leap ? kLickerLeapReach : attack == tongue ? kLickerTongueReach : kLickerClaw;
        }
        if (attack < 0 || d > std::max(reach, 100.0f) + 10.0f) continue;
        if (slot && now - slot->tick < 250) continue;  // its request taken at its next update; refused: asked again
        const char* attackName = ActionNameOf(e, static_cast<uint32_t>(attack));
        // Its grabs (a Majini's Catch, the licker's tongue and leap) are asked with their target as the other unit.
        const bool catches = std::strstr(attackName, "Catch") != nullptr || std::strstr(attackName, "Tongue") != nullptr ||
                             std::strstr(attackName, "Mount") != nullptr;
        if (slot && catches && slot->caught && now - slot->caught < 3000) continue;
        if (!slot) {
            slot = &asked[0];
            for (Asked& a : asked)
                if (a.tick < slot->tick) slot = &a;
            *slot = {};
            slot->enemy = e;
        }
        slot->tick = now | 1;
        if (catches) slot->caught = now | 1;
        // Its goal and yaw on its target (its attacks turn it there; a licker's leap heads for that goal: forced from a run, it leapt
        // towards its path's point and hung in the air - user, 2026-11-16).
        if (majini || licker) {
            mem::SafeWrite(reinterpret_cast<void*>(e + 0x1B80), tp, sizeof(tp));
            mem::Write(e + 0x1B74, std::atan2(tp[0] - ep[0], tp[2] - ep[2]));
        }
        uintptr_t fn = 0;
        if (!mem::Read(vtable + 0xDC, fn) || !fn) continue;
        const bool ok = CallEnemyRequest(fn, e, attack, catches ? target : 0);
        if (ok) {
            slot->askedAction = static_cast<uint32_t>(attack);
            slot->askedAt = now | 1;
        }
        if (ok && licker && d > kLickerClaw) ++slot->turn;  // the far ones in turn
        if (plagaB) ++slot->turn;  // refused too: the other one next (never stuck on one its state refuses)
        if (ok && plagaB) {
            LOG("forced attack: the plaga B of %08X at %.0f cm -> %s", static_cast<unsigned>(e), d, plagaBite >= 0 ? "its bite" : "its headbutt");
        }
        if (ok && licker) LOG("forced attack: the licker %08X at %.0f cm -> %s", static_cast<unsigned>(e), d, attackName);
        if (ok && executioner) {
            slot->turn = (slot->turn + 1) % static_cast<int>(std::size(kExecutionerTurns));
            LOG("forced attack: the Executioner %08X at %.0f cm -> %s (next turn %d)", static_cast<unsigned>(e), d, attackName, slot->turn);
        }
        const std::string key = std::string(name) + " -> " + attackName;
        if (std::find(logged.begin(), logged.end(), key) == logged.end() && logged.size() < 64) {
            logged.push_back(key);
            LOG("forced attack: %08X's %s at %.0f cm (reach %.0f) -> %X %s: %s", static_cast<unsigned>(e), name, d, reach, attack,
                attackName, ok ? "asked" : "refused");
        }
    }
}

void MajiniRushRequest(uintptr_t enemy, int* action, uintptr_t caller) {
    if (!enemy || !action || *action < 0) return;
    MajiniRushRequestCore(enemy, action, caller);
    if (*action >= 0) NoteEnemyAttack(enemy, *action, caller);
    if (*action >= 0) {
        const char* now = ActionNameOf(enemy, static_cast<uint32_t>(*action));
        if (std::strncmp(now, "cEm10Act", 8) == 0 && IsRushName(now)) NoteRushStart(enemy);
    }
}

void MajiniRushRequestCore(uintptr_t enemy, int* action, uintptr_t caller) {
    if (!g_moreRushes.load(std::memory_order_relaxed) || !enemy || !action || *action < 0 || EscapeCooldown(enemy)) return;
    const uintptr_t base = reinterpret_cast<uintptr_t>(mem::Base());
    if (caller < base || caller >= base + 0x1000000) return;  // the trainer's own requests
    const char* asked = ActionNameOf(enemy, static_cast<uint32_t>(*action));
    if (std::strncmp(asked, "cEm10Act", 8) != 0) return;  // the Majini family's actions only
    // Never with its plaga out (user, 2026-11-16: "the parasite made a Majini grab with the arms it does not have: natively it cannot"; logged:
    // its walk turned into DashCatch): its own plaga attacks only.
    uintptr_t parasite = 0;
    if (PlagaUnit(enemy) || (mem::Read(enemy + 0x1F9C, parasite) && parasite)) return;
    const char* rush = std::strcmp(asked, "cEm10ActAtkOneHand") == 0   ? "cEm10ActAtkDashOneHand"
                       : std::strcmp(asked, "cEm10ActAtkBothHand") == 0 ? "cEm10ActAtkDashBothHand"
                       : std::strcmp(asked, "cEm10ActAtkStunRod") == 0  ? "cEm10ActAtkDashStunRod"
                       : std::strcmp(asked, "cEm10ActCatch") == 0       ? "cEm10ActDashCatch"
                                                                         : nullptr;
    // Its rush heads for its goal point +0x1B80 (the dash's update turns it there every frame: VA 0xC14240 -> VA 0xC00540, which writes
    // the yaw +0x1B74): the AI puts that point on its target when it asks an attack, but a walk's or a run's is a point of its path (user,
    // 2026-11-12: "the native rushes aim at the character, here they rush in every direction"; measured: a walk's goal 2 m ahead of it,
    // 8-10 m from player 1, and a converted rush facing 115 degrees away from him). So the goal is put on its target, a player, here.
    uintptr_t target = 0;
    float e[3]{}, t[3]{};
    const bool haveTarget = mem::Read(enemy + 0x1BA4, target) && target && actors::PlayerIndex(target) >= 0 &&
                            mem::SafeRead(reinterpret_cast<void*>(enemy + 0x30), e, sizeof(e)) &&
                            mem::SafeRead(reinterpret_cast<void*>(target + 0x30), t, sizeof(t));
    bool approach = false;
    if (!rush && (std::strcmp(asked, "cEm10ActWalk") == 0 || std::strcmp(asked, "cEm10ActRun") == 0)) {
        if (!haveTarget) return;
        const float dx = t[0] - e[0], dz = t[2] - e[2];
        const float d = std::hypot(dx, dz);
        if (d < kDashCatchFrom || d > kDashTo || std::fabs(e[1] - t[1]) > 150.0f) return;
        // Facing its target already, as a native rush starts (not a half turn on the spot into the dash).
        float q[4]{};
        if (!mem::SafeRead(reinterpret_cast<void*>(enemy + 0x40), q, sizeof(q))) return;
        float off = 2.0f * std::atan2(q[1], q[3]) - std::atan2(dx, dz);
        while (off > 3.14159265f) off -= 6.2831853f;
        while (off < -3.14159265f) off += 6.2831853f;
        if (std::fabs(off) > kRushFacing || !RushRollDue(enemy)) return;
        // What it holds: a melee weapon (the blades, clubs, axes, wrenches, the bottle), or nothing (a grab).
        uintptr_t weapon = 0;
        const char* held = mem::Read(enemy + 0x1B6C, weapon) && weapon ? UnitClassName(weapon) : nullptr;
        static const char* const kMelee[] = { "uWp50", "uWp51", "uWp55", "uWp5a", "uWp69", "uWp72", "uWp73" };
        bool melee = false;
        for (const char* w : kMelee) melee = melee || (held && std::strcmp(held, w) == 0);
        const bool stunRod = held && std::strcmp(held, "uWp65") == 0;  // the soldiers' stun rod (2026-11-16)
        if (held && !melee && !stunRod) return;  // a gun, a torch, dynamite...: its own attacks
        rush = stunRod ? "cEm10ActAtkDashStunRod" : melee ? "cEm10ActAtkDashOneHand" : "cEm10ActDashCatch";
        approach = true;
    }
    if (!rush) return;
    // Only from where it can hit: a dash too close runs through its target, a dash grab too far grabs the air.
    if (haveTarget) {
        const float d = std::hypot(t[0] - e[0], t[2] - e[2]);
        const bool grab = std::strcmp(rush, "cEm10ActDashCatch") == 0;
        if (grab ? (d < kDashCatchFrom || d > kDashCatchTo) : (d < kDashFrom || d > kDashTo)) return;
    } else if (approach) {
        return;
    }
    if (!RollRush()) return;
    const int index = ActionIndexOf(enemy, rush);
    if (index < 0) return;
    if (haveTarget) {  // the goal and the yaw on its target (the action's setup runs at its next update)
        mem::SafeWrite(reinterpret_cast<void*>(enemy + 0x1B80), t, sizeof(t));
        const float dx = t[0] - e[0], dz = t[2] - e[2];
        if (dx * dx + dz * dz >= 1.0f) mem::Write(enemy + 0x1B74, std::atan2(dx, dz));
    }
    LOG("more rushes: %08X's %X (%s) -> %X (%s)%s, at player %d", static_cast<unsigned>(enemy), *action, asked, index, rush,
        approach ? ", from its approach" : "", haveTarget ? actors::PlayerIndex(target) + 1 : 0);
    *action = index;
}

void ExecutionerReleaseReaction(uintptr_t enemy, int* action, uintptr_t caller) {
    const int r = g_releaseReaction.load(std::memory_order_relaxed);
    const bool escape = *action == static_cast<int>(kHangingEscape);
    if (r <= 0 || ((*action < 0x1D || *action > 0x1F) && !escape)) return;
    if (escape && g_letEscape.exchange(false)) return;  // the safety's own request
    const uintptr_t base = reinterpret_cast<uintptr_t>(mem::Base());
    if (caller < base || caller >= base + 0x1000000) return;
    uintptr_t vtable = 0;
    uint32_t current = 0;
    if (!mem::Read(enemy, vtable) || (vtable != base + 0xB748A8 && vtable != base + kHangerVtableRva) ||
        !mem::Read(enemy + 0x10E0, current) || (current != kHanging && current != kExecCatch) ||
        (escape && current != kHanging))
        return;
    LOG("release: %08X's %s %X in its catch %X -> %X", static_cast<unsigned>(enemy), escape ? "escape" : "Dmg", *action,
        current, ReleaseReaction());
    *action = static_cast<int>(ReleaseReaction());
    if (current == kHanging) {  // the safety: from the hanging only (its escape is the game's way out there)
        g_releasedEnemy = enemy;
        g_releasedTick = GetTickCount() | 1;
    }
}

namespace {
// The safety: player 1 still held a second after a replaced release gets the game's escape.
void TickReleaseSafety() {
    const DWORD tick = g_releasedTick.load();
    if (!tick || GetTickCount() - tick < 1000) return;
    const uintptr_t enemy = g_releasedEnemy.exchange(0);
    g_releasedTick = 0;
    const uintptr_t p1 = actors::Player(0);
    uint32_t action = 0;
    if (!enemy || !p1 || !mem::Read(p1 + 0x10E0, action) || (action != 0x80000000 && action != 0x84)) return;
    g_letEscape = true;
    LOG("release: player 1 still held a second after, the game's escape asked (%s)",
        RequestEnemyAction(enemy, kHangingEscape) ? "accepted" : "refused");
    g_letEscape = false;
}
}  // namespace

bool FreePlayer1FromLicker() {
    for (int kind = 0; kind < kHolderKinds; ++kind) {
        uint32_t escape = kMountMiss;
        if (const uintptr_t holder = HolderOfPlayer1(kind, &escape)) return RequestEnemyAction(holder, escape);
    }
    return false;
}

bool GrabGraceRefusesDamage() {
    const bool fatal = g_fatalGrabs.load(std::memory_order_relaxed) && Player1Dying();
    if ((!g_graceOn.load(std::memory_order_relaxed) && !fatal) || !g_strugglePrompt.load(std::memory_order_relaxed))
        return false;
    const DWORD since = g_heldSince.load(std::memory_order_relaxed);
    if (!since) return false;
    const DWORD elapsed = static_cast<int32_t>(GetTickCount() - since) > 0 ? GetTickCount() - since : 0;
    DWORD window = g_gameWindow.load(std::memory_order_relaxed);
    if (!window) {  // first damage of this grab: the game's window ends now
        window = elapsed ? elapsed : 1;
        g_gameWindow = window;
        const float factor = g_graceFactor.load(std::memory_order_relaxed);
        if (factor > 1.0f) LOG("grab: game window %.2f s, without damage until %.2f s", window / 1000.0f, window * factor / 1000.0f);
        else LOG("grab: first damage after %.2f s", window / 1000.0f);
    }
    const float factor = g_graceFactor.load(std::memory_order_relaxed);
    return !fatal && g_graceOn.load(std::memory_order_relaxed) && factor > 1.0f &&
           static_cast<float>(elapsed) < static_cast<float>(window) * factor;
}

bool FatalGrabHolds() {
    if (!g_fatalGrabs.load(std::memory_order_relaxed)) return false;
    const uintptr_t p1 = actors::Player(0);
    uint32_t action = 0;
    return p1 && mem::Read(p1 + 0x10E0, action) && (action == 0x80000000 || action == 0x84);
}

namespace {
uintptr_t g_fatalBack = 0;    // render thread: the back holder already sent to its neck break
uintptr_t g_fatalLicker = 0;  // the licker already asked its finish
uintptr_t g_fatalFront = 0;   // the Majini whose front grab is cut
int g_fatalFrontCut = 0;      // its last state cut (1 grab-in, 2 choking bite)

// A held unit's layer 0 motion set to frame `to` (its end at most); the other side of the hold too when `also`.
void CutMotion(uintptr_t unit, float to) {
    float frame = 0, length = 0;
    if (!mem::Read(unit + 0x398, frame) || !mem::Read(unit + 0x39C, length) || length <= 1.0f || frame >= to) return;
    mem::Write(unit + 0x398, std::min(to, length - 0.5f));
}

// A Majini holding player 1 by the front (cEm10ActNeckHang) within 2.5 m, its action object in `object`.
uintptr_t FrontHolder(uintptr_t p1, uintptr_t& object) {
    float pos[3]{};
    if (!mem::SafeRead(reinterpret_cast<void*>(p1 + 0x30), pos, sizeof(pos))) return 0;
    for (uintptr_t e : actors::Enemies()) {
        uint32_t action = 0, count = 0;
        uintptr_t table = 0;
        float at[3]{};
        object = 0;
        if (!mem::Read(e + 0x10E0, action) || action != 0x99 || !mem::Read(e + 0x10D0, count) || action >= count ||
            count > 0x200 || !mem::Read(e + 0x10DC, table) || !table || !mem::Read(table + 4 * action, object) || !object)
            continue;
        const char* cls = UnitClassName(object);
        if (!cls || std::strcmp(cls, "cEm10ActNeckHang") != 0 ||
            !mem::SafeRead(reinterpret_cast<void*>(e + 0x30), at, sizeof(at)) ||
            (at[0] - pos[0]) * (at[0] - pos[0]) + (at[2] - pos[2]) * (at[2] - pos[2]) > 250.0f * 250.0f)
            continue;
        return e;
    }
    return 0;
}

void TickFatalGrabs() {
    if (!g_graceOn.load(std::memory_order_relaxed)) TickGrabGrace();  // the speed-up to the first bite
    const uintptr_t p1 = actors::InGame() ? actors::Player(0) : 0;
    uint32_t action = 0;
    if (!p1 || !Player1Dying() || !mem::Read(p1 + 0x10E0, action) || action != 0x80000000) {
        g_fatalBack = g_fatalLicker = g_fatalFront = 0;
        g_fatalFrontCut = 0;
        return;
    }
    uintptr_t object = 0;
    if (const uintptr_t front = FrontHolder(p1, object)) {
        if (front != g_fatalFront) {
            g_fatalFront = front;
            g_fatalFrontCut = 0;
        }
        uint8_t state = 0;
        float frame = 0;
        uint32_t motion = 0;
        mem::Read(p1 + 0x384, motion);
        const bool his = ((motion >> 8) & 0xFF) == 0xF;  // his side in his event (bank F, the Majini's list lent)
        if (mem::Read(object + 0x14, state) && mem::Read(front + 0x398, frame) && state > g_fatalFrontCut &&
            ((state == 1 && frame >= kGrabInSettled) || state == 2)) {
            const float to = (state == 1 ? kGrabInEnd : kChokeEnd) + 0.5f;
            g_fatalFrontCut = state;
            CutMotion(front, to);
            if (his) CutMotion(p1, to);
            LOG("fatal grab: front grab while dying, %08X's %s cut at frame %.0f (player 1's %X%s)", static_cast<unsigned>(front),
                state == 1 ? "grab-in" : "choking bite", frame, motion & 0xFFFF, his ? "" : ", not his side of it");
        }
    }
    if (const uintptr_t holder = BackHolder(p1); holder && holder != g_fatalBack) {
        g_fatalBack = holder;
        LOG("fatal grab: back hold while dying, neck break %s", StartReversedNeckBreak(holder) ? "started" : "refused");
    }
    const DWORD since = g_heldSince.load();
    if (const uintptr_t licker = HolderOfPlayer1(kLicker); licker && licker != g_fatalLicker && since &&
                                                            GetTickCount() - since >= kMinHoldMs) {
        g_fatalLicker = licker;
        LOG("fatal grab: licker pounce while dying, its finish %s",
            RequestEnemyAction(licker, kMountFinish) ? "asked" : "refused");
    }
}
}  // namespace

void RegisterLicker() {
    Feature& escape = Add({ .id = "combat.licker_escape", .name = "Se libérer seul d'un licker",
                            .help = "Quand un licker te saute dessus (normalement seul le partenaire peut t'en sortir), "
                                    "un prompt apparaît : martèle les touches indiquées (Q / D en AZERTY, A / D en QWERTY) "
                                    "pour remplir la jauge et repousser le licker. Raté : il t'achève comme d'habitude. "
                                    "Le curseur règle le nombre d'appuis. Indépendant de l'aide de Sheva.",
                            .category = "Combat", .kind = Kind::Toggle,
                            .available = [] { return game::IsSupported(); },
                            .value = 25, .valueMin = 3, .valueMax = 40, .valueFormat = "%.0f appuis" });
    g_escape[kLicker] = &escape;
    escape.set = [](bool on) {
        g_escapeOn[kLicker] = on;
        if (!on) g_struggle[kLicker] = {};
        return true;
    };
    escape.tick = [] { TickEscape(kLicker); };
    Feature& axeMan = Add({ .id = "combat.axeman_escape", .name = "Se libérer seul du monstre à la hache (Lost in Nightmares)",
                            .help = "Quand le monstre à la hache de Lost in Nightmares t'attrape (normalement seul le "
                                    "partenaire peut t'en sortir), un prompt apparaît : martèle les touches indiquées (Q / D "
                                    "en AZERTY, A / D en QWERTY) pour remplir la jauge ; il s'agenouille et te lâche. Raté : "
                                    "il t'exécute comme d'habitude, et plus vite qu'un licker. Le curseur règle le nombre "
                                    "d'appuis.",
                            .category = "Combat", .kind = Kind::Toggle,
                            .available = [] { return game::IsSupported(); },
                            .value = 10, .valueMin = 3, .valueMax = 40, .valueFormat = "%.0f appuis" });
    g_escape[kAxeMan] = &axeMan;
    axeMan.set = [](bool on) {
        g_escapeOn[kAxeMan] = on;
        if (!on) g_struggle[kAxeMan] = {};
        return true;
    };
    axeMan.tick = [] { TickEscape(kAxeMan); };
    Feature& spider = Add({ .id = "combat.spider_escape", .name = "Se libérer seul d'un parasite araignée",
                            .help = "Quand un parasite araignée te saute dessus et te tient (normalement seul le partenaire "
                                    "peut t'en sortir), un prompt apparaît : martèle les touches indiquées (Q / D en AZERTY, "
                                    "A / D en QWERTY, ou le stick gauche) pour remplir la jauge et l'arracher. Raté : la "
                                    "prise continue comme d'habitude. Le curseur règle le nombre d'appuis.",
                            .category = "Combat", .kind = Kind::Toggle,
                            .available = [] { return game::IsSupported(); },
                            .value = 10, .valueMin = 3, .valueMax = 40, .valueFormat = "%.0f appuis" });
    g_escape[kSpider] = &spider;
    spider.set = [](bool on) {
        g_escapeOn[kSpider] = on;
        if (!on) g_struggle[kSpider] = {};
        return true;
    };
    spider.tick = [] { TickEscape(kSpider); };
    Add({ .id = "combat.executioner_release", .name = "Réaction du bourreau à la libération",
          .help = "Ce que fait le bourreau (et le monstre à la hache de Lost in Nightmares) quand tu te libères de sa prise, "
                  "seul (prompt du trainer) ou grâce à un coup qu'il reçoit (ton partenaire). Coup reçu : sa réaction du "
                  "jeu. À genoux : il s'agenouille, ce qui ouvre un corps à corps. Recul : un pas en arrière.",
          .category = "Combat", .kind = Kind::Choice,
          .tick = TickReleaseSafety,
          .available = [] { return game::IsSupported(); },
          .choose = [](int index) {
              if (index > 0 && !EnsureEnemyActionHook()) return false;
              g_releaseReaction = index;
              return true;
          },
          .value = 0, .valueMin = 0, .valueMax = 2, .valueFormat = "%.0f",
          .choices = { "Coup reçu (par défaut)", "À genoux (ouvre un corps à corps)", "Recul d'un pas" } });
    OnHud(HudKind::Prompt, DrawStruggle);
    OnHud(HudKind::Prompt, DrawNdesuGrab);  // ndesu_foot.cpp's grab (SetNdesuGrabPrompts)

    Add({ .id = "combat.auto_escape", .name = "Échappements automatiques",
          .help = "Toutes les prises dont on se libère en se débattant (Majini, langue de licker, chien...) sont gagnées "
                  "tout de suite, sans marteler. Le saut d'un licker aussi si « Se libérer seul d'un licker » est coché.",
          .category = "Combat", .kind = Kind::Toggle,
          .set = [](bool on) {
              if (on && !EnsureStruggleHooks()) return false;
              g_autoEscape = on;
              return true;
          },
          .available = [] { return game::IsSupported(); } });
    Feature& drain = Add({ .id = "combat.licker_drain", .name = "Saisie du licker : drain de vie",
                           .help = "Quand un licker te saute dessus, tu perds de la vie tant qu'il te tient, comme pendant "
                                   "les autres prises (une morsure de Majini draine environ 180 PV/s). Le curseur règle "
                                   "les PV perdus par seconde ; jamais en dessous de 1 PV (c'est son coup final qui tue). "
                                   "La vie infinie et l'invincibilité protègent toujours.",
                           .category = "Combat", .kind = Kind::Toggle,
                           .available = [] { return game::IsSupported(); },
                           .value = 200, .valueMin = 20, .valueMax = 400, .valueFormat = "%.0f PV/s" });
    Feature* const pd = &drain;
    drain.set = [pd](bool on) {
        if (on && !EnsureDrainHook()) return false;
        g_drainRate = pd->value;
        g_drainDebt = 0;
        g_drainOn = on;
        return true;
    };
    drain.tick = [pd] { g_drainRate.store(pd->value, std::memory_order_relaxed); };

    Feature& easy = Add({ .id = "combat.easy_struggle", .name = "Débattement facile",
                          .help = "Chaque mouvement gauche / droite compte plusieurs fois quand tu te débats (prises du "
                                  "jeu et prompt du licker) : le curseur règle le multiplicateur. Le jeu demande environ "
                                  "27 allers-retours normalement.",
                          .category = "Combat", .kind = Kind::Toggle,
                          .available = [] { return game::IsSupported(); },
                          .value = 3, .valueMin = 1.5f, .valueMax = 10, .valueFormat = "x%.1f" });
    Feature* const pe = &easy;
    easy.set = [pe](bool on) {
        if (on && !EnsureStruggleHooks()) return false;
        g_easyFactor = pe->value;
        g_easyStruggle = on;
        return true;
    };
    easy.tick = [pe] { g_easyFactor.store(pe->value, std::memory_order_relaxed); };

    {
        Feature& butcher = Add({ .id = "enemies.mad_butcher", .name = "Bourreau en folie (Mad Butcher)",
                                 .help = "Comme l'option « Mad Butcher » du Ultimate Trainer : chaque attaque du bourreau devient "
                                         "son enchaînement de frappes horizontales, et dès qu'il est à la distance du curseur "
                                         "de toi il s'y met au lieu de marcher ou courir.",
                                 .category = "Ennemis", .kind = Kind::Toggle,
                                 .available = [] { return game::IsSupported(); },
                                 .value = 6, .valueMin = 2, .valueMax = 20, .valueFormat = "%.0f m" });
        Feature* const pb = &butcher;
        butcher.set = [pb](bool on) {
            if (on && !EnsureEnemyActionHook()) return false;
            g_madButcherReach = pb->value * 100.0f;
            g_madButcher = on;
            return true;
        };
        butcher.tick = [pb] { g_madButcherReach.store(pb->value * 100.0f, std::memory_order_relaxed); };
        Feature& chance = Add({ .id = "enemies.mad_butcher_chance", .name = "Bourreau en folie : chance",
                                .help = "La chance que le bourreau passe en folie, avec « Bourreau en folie » : à chaque attaque, et au "
                                        "plus une fois toutes les 3 s quand il s'approche à la distance réglée. 100 % (ou décoché) : "
                                        "toujours, comme avant.",
                                .category = "Ennemis", .kind = Kind::Toggle,
                                .available = [] { return game::IsSupported(); },
                                .value = 100, .valueMin = 0, .valueMax = 100, .valueFormat = "%.0f %%", .defaultOn = true });
        Feature* const pbc = &chance;
        chance.set = [pbc](bool on) {
            g_madButcherChance = on ? pbc->value : 100.0f;
            return true;
        };
        chance.tick = [pbc] { g_madButcherChance.store(pbc->value, std::memory_order_relaxed); };
    }
    {
        Feature& chainsaw = Add({ .id = "enemies.mad_chainsaw", .name = "Majini tronçonneuse en folie (Mad Chainsaw)",
                                  .help = "Comme l'option « Mad Chainsaw » du Ultimate Trainer : chaque attaque du Majini à la "
                                          "tronçonneuse devient sa tronçonneuse dans tous les sens (son état quand il se relève "
                                          "une deuxième fois), et dès qu'il est à la distance du curseur de toi il s'y met au "
                                          "lieu de marcher ou courir.",
                                  .category = "Ennemis", .kind = Kind::Toggle,
                                  .available = [] { return game::IsSupported(); },
                                  .value = 6, .valueMin = 2, .valueMax = 20, .valueFormat = "%.0f m" });
        Feature* const pc = &chainsaw;
        chainsaw.set = [pc](bool on) {
            if (on && !EnsureEnemyActionHook()) return false;
            g_madChainsawReach = pc->value * 100.0f;
            g_madChainsaw = on;
            return true;
        };
        chainsaw.tick = [pc] { g_madChainsawReach.store(pc->value * 100.0f, std::memory_order_relaxed); };
        Feature& chance = Add({ .id = "enemies.mad_chainsaw_chance", .name = "Majini tronçonneuse en folie : chance",
                                .help = "La chance que le Majini à la tronçonneuse passe en folie, avec « Majini tronçonneuse en "
                                        "folie » : à chaque attaque, et au plus une fois toutes les 3 s quand il s'approche à la "
                                        "distance réglée. 100 % (ou décoché) : toujours, comme avant.",
                                .category = "Ennemis", .kind = Kind::Toggle,
                                .available = [] { return game::IsSupported(); },
                                .value = 100, .valueMin = 0, .valueMax = 100, .valueFormat = "%.0f %%", .defaultOn = true });
        Feature* const pcc = &chance;
        chance.set = [pcc](bool on) {
            g_madChainsawChance = on ? pcc->value : 100.0f;
            return true;
        };
        chance.tick = [pcc] { g_madChainsawChance.store(pcc->value, std::memory_order_relaxed); };
    }
    {
        Feature& rushes = Add({ .id = "enemies.more_rushes", .name = "Ruées des Majini plus fréquentes",
                                .help = "Les Majini te foncent dessus plus souvent : chaque attaque (coup d'arme, saisie) devient "
                                        "sa ruée avec le pourcentage du curseur, et un Majini qui s'approche à 2,5 - 6 m de toi "
                                        "peut se lancer (au plus une fois toutes les 3 s) : ruée avec son arme, ou saisie en "
                                        "courant s'il n'en a pas. Pour le balayage de la parade façon RE6.",
                                .category = "Ennemis", .kind = Kind::Toggle,
                                .available = [] { return game::IsSupported(); },
                                .value = 50, .valueMin = 0, .valueMax = 100, .valueFormat = "%.0f %%" });
        Feature* const pr = &rushes;
        rushes.set = [pr](bool on) {
            if (on && !EnsureEnemyActionHook()) return false;
            g_rushChance = pr->value;
            g_moreRushes = on;
            return true;
        };
        rushes.tick = [pr] { g_rushChance.store(pr->value, std::memory_order_relaxed); };
    }
    Add({ .id = "combat.dying_grab_kill", .name = "Saisies mortelles en étant mourant",
          .help = "Une saisie quand tu es mourant te tue tout de suite avec le coup final de l'ennemi, sans lutte ni "
                  "sauvetage du partenaire : de face, la morsure du Majini arrive aussitôt ; de dos, il te brise la nuque ; "
                  "un licker t'achève ; les autres (chiens...) te tuent à leur première morsure. Le bourreau (qui ne saisit "
                  "pas un mourant) et le Majini à la tronçonneuse passent en folie près de toi : frappes horizontales "
                  "enchaînées, tronçonneuse dans tous les sens, dès les distances réglées dans « Bourreau en folie » et "
                  "« Majini tronçonneuse en folie ». Les ennemis ne saisissent en étant mourant qu'avec « Saisie en étant mourant » (onglet "
                  "Ennemis).",
          .category = "Combat", .kind = Kind::Toggle,
          .set = [](bool on) {
              if (on && (!EnsurePlayerDamageHook() || !EnsureEnemyActionHook())) return false;
              g_fatalGrabs = on;
              return true;
          },
          .tick = TickFatalGrabs,
          .available = [] { return game::IsSupported(); } });
    Feature& back = Add({ .id = "combat.back_grab_presses", .name = "Prise de dos : se libérer en appuyant",
                          .help = "Saisi de dos par un Majini, Chris ne se libère plus tout seul avec le temps : seuls tes "
                                  "appuis remplissent la jauge, comme pour une prise de face, dans le temps du curseur (une "
                                  "barre rouge le montre). Raté : le Majini lui brise la nuque (le neck break de Chris à "
                                  "l'envers) et il meurt.",
                          .category = "Combat", .kind = Kind::Toggle,
                          .available = [] { return game::IsSupported(); },
                          .value = 4, .valueMin = 1, .valueMax = 15, .valueFormat = "%.1f s" });
    Feature* const pb = &back;
    back.set = [pb](bool on) {
        if (on && !EnsureStruggleHooks()) return false;
        if (on && !EnsurePauseMenuWatch()) LOG("back grab: no pause menu watch, its bar runs in the pause");
        g_backSeconds = pb->value;
        g_backPresses = on;
        if (!on) g_backHolder = 0;
        return true;
    };
    back.tick = [pb] {
        g_backSeconds.store(pb->value, std::memory_order_relaxed);
        TickBackHold();
    };
    OnHud(HudKind::Prompt, DrawBackHold);

    Feature& grace = Add({ .id = "combat.grab_grace", .name = "Délai avant les dégâts d'une prise",
                           .help = "Au début d'une prise où l'on peut se débattre, le jeu laisse un moment sans dégâts "
                                   "(environ 1,35 s pour un chien, 2 s pour un Majini, rien pour la langue d'un licker) : "
                                   "le curseur le multiplie (x2 = 2,7 s pour un chien). En se débattant vite on s'échappe "
                                   "sans perdre de vie. Sous x1, plus dur : l'ennemi qui te saisit est accéléré jusqu'à sa "
                                   "première morsure (x0,5 = deux fois plus vite). Pas le saut d'un licker (pas de prompt "
                                   "du jeu).",
                           .category = "Combat", .kind = Kind::Toggle,
                           .available = [] { return game::IsSupported(); },
                           .value = 2, .valueMin = 0.5f, .valueMax = 6, .valueFormat = "x%.1f" });
    Feature* const pg = &grace;
    grace.set = [pg](bool on) {
        if (on && !EnsurePlayerDamageHook()) return false;
        g_graceFactor = pg->value;
        g_heldSince = 0;
        g_gameWindow = 0;
        g_graceOn = on;
        if (!on) RestoreEnemySpeed();
        return true;
    };
    grace.tick = [pg] {
        g_graceFactor.store(pg->value, std::memory_order_relaxed);
        TickGrabGrace();
    };
}
}  // namespace features
