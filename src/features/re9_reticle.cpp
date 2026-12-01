// RESIDENT EVIL requiem's two-phase reticle (user, 2026-11-27: "RE9's two-phase reticle per weapon, replacing RE5's with an option: wide when
// the aim starts, closing when aimed long enough to raise the precision and the criticals - open 15 % fewer criticals, closed the game's rate
// or the weapon sliders'").
// - The game's crosshair: the crosshair function VA 0xB69970 hands its kind to the player's HUD (uIdCockpit00 [P+0x2640], VA 0x9ED350 at
//   VA 0xB69AA5, thiscall(kind) ret 4); that call is replaced by "add esp, 4" while the option is on (none drawn, mouse or pad).
// - The point: a gun's Fire (vtable slot 111, player.cpp's hook; called at VA 0xB95FC0 as Fire([unit+0x1BF0], owner+0x26F0, owner+0x2700))
//   gets the shot's start P+0x26F0 and its aimed point P+0x2700 (read live 2026-11-27: the start at the chest, the point ~12 m ahead); the
//   reticle is drawn at the picture's centre: sampled live (2026-11-27, research: 490 frames of aim), the aim point P+0x2850 / +0x2840 is
//   always there, P+0x2700 only at the shot (written for the Fire, then left in the world: drawn there the reticle jumped about - user).
//   P+0x2850 projected with the camera's matrix (sCamera [RVA 0xE3457C] +0x3B0) trembled as soon as the camera turned (user, 2026-11-28:
//   the point and the matrix a frame apart): the centre itself now; the projection only measures the picture's pixels per degree.
// - The phases: open from the aim's start (and again after each shot) for the delay of its slider, then closed (a short closing). Open, a
//   shot's point is moved at random within the spread cone (its slider, degrees; the circle drawn is that cone at the point's distance), and
//   its critical chance loses its slider's points (knife.cpp HookOnHit: the hit's critical value is the chance x 8 - random % 8 < value).
// - The looks are RE9's own (captured 2026-11-28: videos of the RE9 window while the user aimed every weapon, the reticle's red pixels
//   measured per frame - research/re9/live/reticles, measures.txt; sizes in pixels of RE9's 1600-high picture, scaled to the screen's
//   height): handguns a cross of four ticks closing to a dot (Handgun00: 58 -> 30 in ~0.5 s, then a dot); magnums four diagonal ticks and a
//   centre dot (Revolver00: 94 -> 70 in 0.75 s, then 35 at 0.93 s); machine guns two side ticks and one below (Machinegun00 205 -> 100,
//   Machinegun10 / 20 ~200 -> 78); shotguns two arcs ( ) (Shotgun00 at 150, Shotgun10 at 240). The user, 2026-11-28: a weapon with a stock
//   closes - the handgun's ticks stay round its dot, the MP5's, AK-74's and SIG's ticks get a centre dot, the M3's arcs close into a ring of
//   about 1 cm; without one (VZ61, Ithaca, Hydra, Jail Breaker) no dot, the shotguns' arcs fixed (no phases, no spread nor critical loss).
//   Their colour is RE9's option: white by default (the captures were red, the user's setting there). Phase 1 = the open radius down to the middle one over the delay slider, phase 2 = down
//   to the closed one in 0.15 s. The spread: a shot within the reticle drawn (its radius over the picture's degrees, x the percentage
//   slider); scoped weapons keep their scope.
#include "common/i18n.hpp"
#include "common/actors.hpp"
#include "common/features.hpp"
#include "common/game.hpp"
#include "common/log.hpp"
#include "common/mem.hpp"

#include <windows.h>
#include <imgui.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>

namespace features {

uint16_t PlayerHeldItem(uintptr_t player);  // knife.cpp
bool Player1PadInUse();                     // movement.cpp
bool LaserOnKeyboard();                     // patch_features.cpp: "Laser au clavier/souris"
bool CrosshairOnPad();                      // patch_features.cpp: "Réticule à la manette"
bool AimMarkersHidden();                    // patch_features.cpp: the RE6 quick shot's shot (no laser, no crosshair)
bool EnsurePlayerShotHooks();               // player.cpp: the guns' Fire hooks (Re9ReticleSpread is called there)

namespace {

std::atomic<bool> g_on{ false }, g_spreadOn{ true }, g_criticalOn{ true };
std::atomic<float> g_delay{ 0.7f };      // seconds open before it closes
std::atomic<float> g_spreadPct{ 100.0f };  // the shots' spread: % of the reticle drawn
std::atomic<int> g_look{ -1 };            // the held weapon's look (render thread), for the game thread's shot
std::atomic<float> g_pxPerDeg{ 0.0f };    // the picture's pixels per degree at the aim point (render thread)
std::atomic<float> g_screenH{ 1080.0f };  // the picture's height (render thread)
std::atomic<float> g_critLoss{ 15.0f };  // points of critical chance lost open
std::atomic<int> g_colour{ 0 };           // "Réticule de RE9 : couleur": 0 white (RE9's default), 1 red (the captures'), 2 green, 3 yellow, 4 cyan
// The phase: the aim's start or the last shot (GetTickCount), 0 = not aiming.
std::atomic<DWORD> g_phaseStart{ 0 };
std::atomic<DWORD> g_lastShot{ 0 };
std::atomic<bool> g_lastShotOpen{ false };  // the reticle was open at that shot (its hit's critical, knife.cpp)
std::atomic<float> g_openness{ 0.0f };      // 1 open, 0 closed (render thread)
std::atomic<bool> g_shotReopens{ false };   // the game thread's shot: opened again by the render tick

mem::Patch* g_hideNative = nullptr;

enum class Look { Handgun, MachineGun, Shotgun, Magnum, Other, Scoped, None, Smg, ShortShotgun, SmgStock, StockShotgun };
enum class Shape { Cross, Diagonal, ThreeTicks, Arcs, ClosingArcs, Ring };
// Radii (outer end of the ticks, from the centre) in RE9's 1600-high pixels: open, the end of phase 1, closed; tick length; arcs' half height;
// phases (it closes); a centre dot once closed.
struct LookDef {
    Shape shape;
    float open, mid, closed, tick, arcHalf;
    bool phases, closedDot;
};
LookDef DefOf(Look look) {
    switch (look) {
    // The handgun's ticks 58 -> ~30 (their length 24 -> 14: measured on Handgun00_open / _closed.png), its dot once closed.
    case Look::Handgun: return { Shape::Cross, 58.0f, 40.0f, 30.0f, 0.0f, 0.0f, true, true };
    case Look::Magnum: return { Shape::Diagonal, 94.0f, 70.0f, 35.0f, 26.0f, 0.0f, true, true };
    case Look::Smg: return { Shape::ThreeTicks, 205.0f, 155.0f, 100.0f, 32.0f, 0.0f, true, false };
    case Look::SmgStock: return { Shape::ThreeTicks, 205.0f, 155.0f, 100.0f, 32.0f, 0.0f, true, true };
    case Look::MachineGun: return { Shape::ThreeTicks, 200.0f, 140.0f, 78.0f, 30.0f, 0.0f, true, true };
    case Look::Shotgun: return { Shape::Arcs, 150.0f, 150.0f, 150.0f, 0.0f, 55.0f, false, false };
    case Look::ShortShotgun: return { Shape::Arcs, 240.0f, 240.0f, 240.0f, 0.0f, 62.0f, false, false };
    // The M3 (a stock): its arcs close into a ring of about 1 cm (27 RE9 pixels of radius: 36 pixels across on a 1080-high screen).
    case Look::StockShotgun: return { Shape::ClosingArcs, 150.0f, 90.0f, 27.0f, 0.0f, 55.0f, true, false };
    default: return { Shape::Ring, 60.0f, 40.0f, 12.0f, 0.0f, 0.0f, true, true };
    }
}

Look LookOf(uint16_t item) {
    switch (item) {
    case 0x0102: case 0x0110: case 0x0111: case 0x011E: case 0x011F: case 0x0129: case 0x0112:
        return Look::Handgun;
    case 0x0103:  // VZ61: the submachine gun's (Machinegun00), no stock: no dot
        return Look::Smg;
    case 0x0113:  // MP5: its stock, a dot once closed
        return Look::SmgStock;
    case 0x0109: case 0x011D:  // AK-74, SIG 556: the assault rifles' (Machinegun10 / 20)
        return Look::MachineGun;
    case 0x0104:  // Ithaca: the long pump's (Shotgun00), no stock: fixed
        return Look::Shotgun;
    case 0x0116:  // M3: a stock, its arcs close
        return Look::StockShotgun;
    case 0x0117: case 0x0119:  // Jail Breaker, Hydra: the short one's (Shotgun10)
        return Look::ShortShotgun;
    case 0x010B: case 0x011A: case 0x011B:
        return Look::Magnum;
    case 0x0105: case 0x011C: case 0x0120: case 0x010D: case 0x0135:
        return Look::Scoped;
    case 0x010C: case 0x010F: case 0x0115: case 0x0121:
        return Look::Other;
    default:
        return Look::None;  // knives, grenades, nothing
    }
}

// The game would show its crosshair, not the laser (user, 2026-11-27: "it shows with the laser - it replaces the game's crosshair, so it is
// hidden with the laser"): the keyboard / mouse unless "Laser au clavier/souris", the pad with "Réticule à la manette" (patch_features.cpp's
// marker sites), none during the RE6 quick shot's shot.
bool CrosshairShown() {
    if (AimMarkersHidden()) return false;
    return Player1PadInUse() ? CrosshairOnPad() : !LaserOnKeyboard();
}

// Player 1 aims a gun (aim start 0x1B, aim 0x1C, its end 0x1D, the fire 0x1E; a sheath's gun in the knife aim: draw 0x22, aim 0x23, its
// shot 0x27 - user, 2026-11-28: "no reticle aiming with the sheath's key and a gun in the sheath") with the game's crosshair as his marker.
bool Aiming(uintptr_t p, uint16_t& item) {
    uint32_t action = 0;
    if (!p || !mem::Read(p + 0x10E0, action) || !CrosshairShown()) return false;
    if (!(action >= 0x1B && action <= 0x1E) && action != 0x22 && action != 0x23 && action != 0x27) return false;
    item = PlayerHeldItem(p);
    return LookOf(item) != Look::None;
}

// The render thread: the aim's start and a shot open it; it closes over its two phases (open -> the middle radius over the delay slider, then
// closed in 0.15 s); moving keeps it open and opens it again (user, 2026-11-28: "moving, the reticles stay open; closed, they open again
// when I move" - over a quarter of a second, from 40 cm a second); the aim's end forgets it.
void Tick() {
    static DWORD last = 0;
    static float was[3]{};
    static bool wasValid = false;
    const uintptr_t p = actors::InGame() ? actors::Player(0) : 0;
    uint16_t item = 0;
    const DWORD now = GetTickCount();
    const float dt = last ? std::min(0.1f, static_cast<float>(now - last) / 1000.0f) : 0.0f;
    last = now;
    if (!Aiming(p, item)) {
        g_phaseStart = 0;
        g_openness = 0.0f;
        wasValid = false;
        return;
    }
    float open = g_openness.load(std::memory_order_relaxed);
    if (!g_phaseStart.load(std::memory_order_relaxed)) {
        g_phaseStart = now ? now : 1;
        open = 1.0f;
    }
    float at[3]{};
    bool moving = false;
    if (mem::SafeRead(reinterpret_cast<void*>(p + 0x30), at, sizeof(at))) {
        if (wasValid && dt > 0.0f) moving = std::hypot(at[0] - was[0], at[2] - was[2]) / dt > 40.0f;
        std::memcpy(was, at, sizeof(was));
        wasValid = true;
    }
    if (g_shotReopens.exchange(false)) open = 1.0f;
    if (moving) {
        open = std::min(1.0f, open + dt * 4.0f);
    } else {
        const float delay = std::max(0.05f, g_delay.load(std::memory_order_relaxed));
        open = std::max(0.0f, open - dt * (open > 0.5f ? 0.5f / delay : 0.5f / 0.15f));
    }
    g_openness = open;
}

float RadiusAt(const LookDef& d, float open) {
    if (!d.phases) return d.open;
    return open >= 0.5f ? d.mid + (d.open - d.mid) * (open - 0.5f) * 2.0f : d.closed + (d.mid - d.closed) * open * 2.0f;
}

bool Project(const float* m, const float (&point)[3], ImVec2& out) {
    float clip[4];
    for (int r = 0; r < 4; ++r) clip[r] = m[4 * r] * point[0] + m[4 * r + 1] * point[1] + m[4 * r + 2] * point[2] + m[4 * r + 3];
    if (clip[3] <= 1e-3f) return false;
    const ImVec2 screen = ImGui::GetIO().DisplaySize;
    out = ImVec2((clip[0] / clip[3] * 0.5f + 0.5f) * screen.x, (0.5f - clip[1] / clip[3] * 0.5f) * screen.y);
    return true;
}

void Draw() {
    if (!g_on.load(std::memory_order_relaxed)) return;
    const uintptr_t p = actors::InGame() ? actors::Player(0) : 0;
    uint16_t item = 0;
    if (!Aiming(p, item) || !g_phaseStart.load(std::memory_order_relaxed)) {
        g_look = -1;
        return;
    }
    const Look look = LookOf(item);
    g_look = static_cast<int>(look);
    if (look == Look::Scoped) return;
    float start[3]{}, aimed[3]{}, m[16]{};
    uintptr_t camera = 0;
    if (!mem::SafeRead(reinterpret_cast<void*>(p + 0x26F0), start, sizeof(start)) ||
        !mem::SafeRead(reinterpret_cast<void*>(p + 0x2850), aimed, sizeof(aimed)) ||
        !mem::Read(reinterpret_cast<uintptr_t>(mem::Rva(0xE3457C)), camera) || !camera ||
        !mem::SafeRead(reinterpret_cast<void*>(camera + 0x3B0), m, sizeof(m)))
        return;
    const ImVec2 screen = ImGui::GetIO().DisplaySize;
    const ImVec2 c(std::floor(screen.x * 0.5f) + 0.5f, std::floor(screen.y * 0.5f) + 0.5f);  // the picture's centre (see the top)
    // The picture's pixels per degree at the aim point (a point a degree beside it, along the world's up): the shots' spread in the reticle.
    {
        const float dx = aimed[0] - start[0], dy = aimed[1] - start[1], dz = aimed[2] - start[2];
        const float distance = std::sqrt(dx * dx + dy * dy + dz * dz);
        const float up[3] = { aimed[0], aimed[1] + distance * std::tan(3.14159265f / 180.0f), aimed[2] };
        ImVec2 a, e;
        if (distance > 1.0f && Project(m, aimed, a) && Project(m, up, e)) g_pxPerDeg = std::max(1.0f, std::hypot(e.x - a.x, e.y - a.y));
    }
    g_screenH = screen.y;
    const float px = screen.y / 1600.0f;  // RE9's pixels (its picture 1600 high) on this screen
    const LookDef d = DefOf(look);
    const float open = g_openness.load(std::memory_order_relaxed);
    const float radius = RadiusAt(d, open) * px;
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    static const ImU32 kColours[] = { IM_COL32(245, 245, 245, 255), IM_COL32(205, 48, 10, 255), IM_COL32(60, 220, 70, 255),
                                      IM_COL32(245, 215, 40, 255), IM_COL32(40, 220, 235, 255) };
    const ImU32 red = kColours[std::clamp(g_colour.load(std::memory_order_relaxed), 0, 4)], shadow = IM_COL32(0, 0, 0, 90);
    const bool closed = d.phases && open <= 0.02f;
    const float thick = std::max(1.5f, 2.6f * px), tick = d.tick * px;
    auto line = [&](ImVec2 a, ImVec2 b) {
        dl->AddLine(a, b, shadow, thick + 1.5f);
        dl->AddLine(a, b, red, thick);
    };
    auto dot = [&](float r) {
        dl->AddCircleFilled(c, r + 1.0f, shadow);
        dl->AddCircleFilled(c, r, red);
    };
    auto ray = [&](float angle, float outer, float length) {  // a tick from the centre's way at `angle`, its outer end at `outer`
        const float ca = std::cos(angle), sa = std::sin(angle), inner = std::max(0.0f, outer - length);
        line(ImVec2(c.x + ca * inner, c.y + sa * inner), ImVec2(c.x + ca * outer, c.y + sa * outer));
    };
    constexpr float kRight = 0.0f, kDown = 1.5707963f, kLeft = 3.1415927f, kUp = -1.5707963f;
    switch (d.shape) {
    case Shape::Cross: {  // RE9's handgun: four ticks (shorter as they close, kept round the dot - user), a dot once closed
        const float length = (6.0f + 0.31f * RadiusAt(d, open)) * px;
        for (float a : { kRight, kDown, kLeft, kUp }) ray(a, radius, length);
        if (closed) dot(3.5f * px + 0.8f);
        break;
    }
    case Shape::Diagonal:  // RE9's magnum: four diagonal ticks, a centre dot once past its first phase
        for (int k = 0; k < 4; ++k) ray(0.7853982f + 1.5707963f * k, radius, std::min(tick, radius * 0.7f));
        if (open < 0.5f) dot(5.0f * px + 0.8f);
        break;
    case Shape::ThreeTicks: {  // RE9's machine guns: two side ticks and one below the centre; a dot once closed with a stock
        ray(kRight, radius, tick);
        ray(kLeft, radius, tick);
        ray(kDown, radius * 0.28f + tick, tick);
        if (closed && d.closedDot) dot(3.5f * px + 0.8f);
        break;
    }
    case Shape::ClosingArcs: {  // the M3: two arcs round the centre, closing into a ring (their span grows to half a turn each)
        const float spanOpen = std::asin(std::min(1.0f, d.arcHalf / d.open));
        const float share = d.open > d.closed ? std::clamp((d.open - RadiusAt(d, open)) / (d.open - d.closed), 0.0f, 1.0f) : 1.0f;
        const float span = spanOpen + (1.5707963f - spanOpen) * share;
        for (int side : { -1, 1 }) {
            const float mid = side > 0 ? 0.0f : 3.1415927f;
            dl->PathArcTo(c, radius, mid - span, mid + span, 40);
            dl->PathStroke(shadow, 0, thick + 1.5f);
            dl->PathArcTo(c, radius, mid - span, mid + span, 40);
            dl->PathStroke(red, 0, thick);
        }
        break;
    }
    case Shape::Arcs: {  // RE9's shotguns: two arcs ( ), fixed
        const float half = d.arcHalf * px;
        // The arc through (radius, 0) and (radius - bulge, +-half): a circle's part round the centre's side.
        const float bulge = half * 0.35f, rc = (half * half + bulge * bulge) / (2.0f * bulge);
        const float span = std::asin(std::min(1.0f, half / rc));
        for (int side : { -1, 1 }) {
            const ImVec2 o(c.x + side * (radius - rc), c.y);
            const float a0 = side > 0 ? -span : 3.1415927f - span, a1 = side > 0 ? span : 3.1415927f + span;
            dl->PathArcTo(o, rc, a0, a1, 24);
            dl->PathStroke(shadow, 0, thick + 1.5f);
            dl->PathArcTo(o, rc, a0, a1, 24);
            dl->PathStroke(red, 0, thick);
        }
        break;
    }
    default:
        dl->AddCircle(c, radius, shadow, 48, thick + 1.5f);
        dl->AddCircle(c, radius, red, 48, thick);
        dot(2.0f * px + 0.8f);
        break;
    }
}

void SetNativeHidden(bool hide) {
    if (!g_hideNative) {
        if (!game::IsSupported()) return;
        // VA 0xB69AA5: call VA 0x9ED350 (the crosshair's kind to the HUD) -> add esp, 4 (its argument dropped), two nops.
        g_hideNative = new mem::Patch("RE9 reticle: no game crosshair", 0x769AA5, { 0xE8, 0xA6, 0x38, 0xE8, 0xFF },
                                      { 0x83, 0xC4, 0x04, 0x90, 0x90 });
    }
    if (hide) g_hideNative->Apply();
    else g_hideNative->Restore();
}

}  // namespace

// player.cpp's Fire hook (game thread), player 1's gun: the shot's aimed point moved within the open cone (saved: put back after the Fire).
bool Re9ReticleSpread(uintptr_t startAddress, uintptr_t aimedAddress, float (&saved)[3]) {
    if (!g_on.load(std::memory_order_relaxed) || !g_phaseStart.load(std::memory_order_relaxed)) return false;  // the laser: no phases
    const DWORD now = GetTickCount();
    const int lookIndex = g_look.load(std::memory_order_relaxed);
    const LookDef def = DefOf(static_cast<Look>(lookIndex < 0 ? static_cast<int>(Look::Other) : lookIndex));
    if (!def.phases) return false;  // the shotguns: RE9's arcs never close (their own pellet spread)
    const float open = g_openness.load(std::memory_order_relaxed);
    g_lastShot = now ? now : 1;
    g_lastShotOpen = open > 0.0f;  // not yet fully closed
    g_shotReopens = true;          // a shot opens it again
    if (open <= 0.0f || !g_spreadOn.load(std::memory_order_relaxed)) return false;
    const float pxPerDeg = g_pxPerDeg.load(std::memory_order_relaxed);
    const float screenH = g_screenH.load(std::memory_order_relaxed);
    // The drawn reticle's radius in degrees (the closed one's spread kept: within the closed reticle too, but not beyond the open one's share).
    const float spreadDeg = pxPerDeg > 0.0f ? (RadiusAt(def, open) - def.closed) * screenH / 1600.0f / pxPerDeg *
                                                  g_spreadPct.load(std::memory_order_relaxed) / 100.0f
                                            : 0.0f;
    if (spreadDeg <= 0.0f) return false;
    float start[3]{}, aimed[3]{};
    if (!mem::SafeRead(reinterpret_cast<void*>(startAddress), start, sizeof(start)) ||
        !mem::SafeRead(reinterpret_cast<void*>(aimedAddress), aimed, sizeof(aimed)))
        return false;
    float d[3] = { aimed[0] - start[0], aimed[1] - start[1], aimed[2] - start[2] };
    const float distance = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    if (distance < 1.0f) return false;
    for (float& v : d) v /= distance;
    // Two directions across the shot (any up not along it).
    float u[3] = { 0.0f, 1.0f, 0.0f };
    if (std::fabs(d[1]) > 0.9f) u[0] = 1.0f, u[1] = 0.0f;
    float a[3] = { d[1] * u[2] - d[2] * u[1], d[2] * u[0] - d[0] * u[2], d[0] * u[1] - d[1] * u[0] };
    const float la = std::sqrt(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]);
    for (float& v : a) v /= la;
    const float b[3] = { d[1] * a[2] - d[2] * a[1], d[2] * a[0] - d[0] * a[2], d[0] * a[1] - d[1] * a[0] };
    // A point of the disc the cone cuts at the point's distance, uniform over its area.
    static uint32_t seed = 0;
    if (!seed) seed = now | 1u;
    auto next = [] {
        seed ^= seed << 13;
        seed ^= seed >> 17;
        seed ^= seed << 5;
        return static_cast<float>(seed % 100000u) / 100000.0f;
    };
    const float r = distance * std::tan(spreadDeg * 3.14159265f / 180.0f) * std::sqrt(next());
    const float angle = next() * 6.2831853f;
    float moved[3];
    for (int k = 0; k < 3; ++k) moved[k] = aimed[k] + (a[k] * std::cos(angle) + b[k] * std::sin(angle)) * r;
    std::memcpy(saved, aimed, sizeof(saved));
    return mem::SafeWrite(reinterpret_cast<void*>(aimedAddress), moved, sizeof(moved));
}

// knife.cpp's HookOnHit, player 1's bullet: the critical value's loss (chance points x 8 / 100), 0 when the reticle was closed at the shot.
float Re9ReticleCriticalLoss() {
    if (!g_on.load(std::memory_order_relaxed) || !g_criticalOn.load(std::memory_order_relaxed)) return 0.0f;
    const DWORD shot = g_lastShot.load(std::memory_order_relaxed);
    if (!shot || GetTickCount() - shot > 600 || !g_lastShotOpen.load(std::memory_order_relaxed)) return 0.0f;
    return g_critLoss.load(std::memory_order_relaxed) * 8.0f / 100.0f;
}

void RegisterRe9Reticle() {
    Feature& main = Add({ .id = "display.re9_reticle", .name = "Réticule de RE9 (deux phases)",
          .help = "Remplace le réticule de RE5 par celui de Resident Evil Requiem, propre à chaque type d'arme : large quand Chris "
                  "commence à viser (et après chaque tir), il se referme après le délai du curseur. Ouvert, les balles partent au "
                  "hasard dans son cercle et les coups critiques sont moins probables (options ci-dessous) ; refermé, le tir est précis "
                  "et le critique est celui de l'arme (ou de ses curseurs du tableau des armes). À la souris comme à la manette. "
                  "Les formes et tailles sont celles de RE9 : croix pour les pistolets, croix en diagonale pour les magnums, trois "
                  "traits pour les mitraillettes et fusils d'assaut, deux arcs pour les fusils à pompe. Les armes à crosse se referment "
                  "(point au centre, cercle pour le M3) ; sans crosse (VZ61, Ithaca, Hydra, Jail Breaker), pas de point et des arcs "
                  "fixes. Aussi en visant avec la touche de l'étui quand il contient une arme à feu.",
          .category = "Affichage", .kind = Kind::Toggle,
          .set = [](bool on) {
              if (on && !EnsurePlayerShotHooks()) return false;
              g_on = on;
              SetNativeHidden(on);
              if (!on) g_phaseStart = 0;
              return true;
          },
          .tick = [] { Tick(); },
          .available = [] { return game::IsSupported(); },
          .value = 0.6f, .valueMin = 0.1f, .valueMax = 3.0f, .valueFormat = "%.1f s" });
    (void)main;
    Add({ .id = "display.re9_reticle_spread_pct", .name = "Réticule de RE9 : dispersion des tirs (ouvert)",
          .help = "Avec « Réticule de RE9 », où part une balle tirée réticule ouvert : au hasard dans le réticule dessiné (100 %), dans une "
                  "partie de celui-ci (moins) ou plus loin (plus). Refermé, le tir est précis. Les fusils à pompe gardent leur propre "
                  "dispersion (leur réticule ne se referme pas, comme dans RE9). Décoché : les tirs restent précis même ouvert.",
          .category = "Affichage", .kind = Kind::Toggle,
          .set = [](bool on) {
              g_spreadOn = on;
              return true;
          },
          .available = [] { return game::IsSupported(); },
          .value = 100.0f, .valueMin = 0.0f, .valueMax = 200.0f, .valueFormat = "%.0f %%", .defaultOn = true });
    Add({ .id = "display.re9_reticle_critical", .name = "Réticule de RE9 : critiques en moins (ouvert)",
          .help = "Avec « Réticule de RE9 », les points de chance de coup critique (tête qui explose) perdus par une balle tirée réticule "
                  "ouvert : 15 % = un pistolet à 50 % de chances passe à 35 %. Refermé, la chance de l'arme reste entière.",
          .category = "Affichage", .kind = Kind::Toggle,
          .set = [](bool on) {
              g_criticalOn = on;
              return true;
          },
          .available = [] { return game::IsSupported(); },
          .value = 15.0f, .valueMin = 0.0f, .valueMax = 100.0f, .valueFormat = "%.0f %%", .defaultOn = true });
    Add({ .id = "display.re9_reticle_colour", .name = "Réticule de RE9 : couleur",
          .help = "La couleur du réticule de RE9 (blanc dans RE9 par défaut ; son menu permet de la changer).",
          .category = "Affichage", .kind = Kind::Choice,
          .available = [] { return game::IsSupported(); },
          .choose = [](int index) {
              g_colour = index;
              return true;
          },
          .value = 0, .valueMin = 0, .valueMax = 4, .valueFormat = "%.0f",
          .choices = { "Blanc", "Rouge", "Vert", "Jaune", "Cyan" } });
    // The sliders' values every frame (they are read on the game thread too).
    OnFrame([] {
        if (Feature* f = Find("display.re9_reticle")) g_delay = f->value;
        if (Feature* f = Find("display.re9_reticle_spread_pct")) g_spreadPct = f->value;
        if (Feature* f = Find("display.re9_reticle_critical")) g_critLoss = f->value;
    });
    OnHud(HudKind::Crosshair, Draw);
    OnRestore([] {
        if (g_hideNative) g_hideNative->Restore();
    });
}

}  // namespace features
