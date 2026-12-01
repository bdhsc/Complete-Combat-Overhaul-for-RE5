// RE9's whetstone in Chris's left hand during the knife repair's sharpening (user, 2026-11-18: "import RE9's whetstone, he sharpens with
// nothing in his hand; put it in the character's hand").
//
// The model: tools/re9_whetstone.py makes RE9's wp3430_00 (its stone held in the hand, x 1.2; not the leather case) an RE5 model on the
// knife's own skeleton (DataDir\models\re9_whetstone*, game data: never in git), loaded by custom_models.cpp as
// "pawn\wp\re5tp\re9_whetstone". The unit wearing it: a hidden copy of Chris's knife (inventory.cpp MakeItemCopy: AddItem at grid
// "none") given the stone's model by uModel::setModel (VA 0x585F50, thiscall(rModel*), ret 4: releases the old model, builds the joints
// of the new one) - set again whenever the unit's own start-up puts its knife back. Its place: player.cpp's coordinate hook
// (SetStoneUnit) in player 1's left hand (joint 13; the right one, 8, for a left-handed character) at RE9's grip: Leon's L_Wep in his
// L_Arm_Hand over 1141_Sharpen's frames 20-217 (its DrawPortableItem track; L_Wep still there, 10.9 / -4.1 / 6.4 cm, 32.6 degrees),
// the hands' axes the same in both games (the converter copies the hands' turns: research/re9/mag_grip.py found C = identity).
#include "common/actors.hpp"
#include "common/arc.hpp"
#include "common/features.hpp"
#include "common/game.hpp"
#include "common/log.hpp"
#include "common/mem.hpp"

#include <windows.h>

#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace features {
float KnifeRepairFrame();                                          // wesker_moves.cpp: the repair's motion frame, -1 when it does not play
int MakeItemCopy(uintptr_t player, uint16_t id, uintptr_t* unit);  // inventory.cpp: a hidden copy of an item (its record, -1)
bool RemoveItemCopy(uintptr_t player, int record);                 // inventory.cpp
bool SetStoneUnit(uintptr_t unit, const float* local, uint32_t joint);  // player.cpp: the unit held in a hand joint (0: none)
void* LoadCustomModel(const char* name);                                // custom_models.cpp
bool SetUnitModel(uintptr_t unit, void* model);                         // custom_models.cpp
void SetStoneShown(bool shown);                                         // player.cpp: drawn there, or not drawn

namespace {
constexpr uint16_t kKnifeItem = 0x0101;  // Chris's knife: the copy's item (its model swapped)
constexpr float kShowFrom = 20.0f, kShowTo = 217.0f;  // 1141_Sharpen's DrawPortableItem frames
// RE9's grip: the stone's attach point (its C_Attach_Hand_A) at Leon's L_Wep, in his L_Arm_Hand (row vectors: its axes, then its place, cm),
// L_Wep at his finger bases (x 10.9: the hand's x points to the fingers, which close towards -y: the palm's side; +z is the thumb's and
// index's side). On Chris (user, 2026-11-18): 2 cm back towards the wrist ("it seems a little forward in his hand"), 1.5 cm up into the
// palm ("bring it nearer the palm: it is not pushed into the hand enough"), then 5 cm from the thumb's side towards the little finger's
// ("too far forward now: back 5 cm" - not towards the wrist: "towards the back of the hand"), the stone centred on his palm.
constexpr float kGrip[16] = { 0.85038f, -0.08602f, -0.51909f, 0.0f,  //
                              0.01732f, 0.99059f,  -0.13578f, 0.0f,  //
                              0.52589f, 0.10648f,  0.84386f,  0.0f,  //
                              10.904f - 2.0f, -4.105f + 1.5f, 6.423f - 5.0f, 1.0f };

void* g_model = nullptr;  // render thread: the stone's rModel (custom_models.cpp holds it)
bool g_failed = false;    // render thread: no copy or model this repair (tried again at the next one)
int g_record = -1;
uintptr_t g_player = 0, g_unit = 0;
int g_setModelCalls = 0;
bool g_wasPlaying = false;

void DropCopy() {
    SetStoneUnit(0, nullptr, 13);
    if (g_record >= 0 && g_player) RemoveItemCopy(g_player, g_record);
    g_record = -1;
    g_player = g_unit = 0;
    g_setModelCalls = 0;
}

// The milliseconds since `from` (QueryPerformanceCounter), for the first sharpening's steps.
double MsSince(const LARGE_INTEGER& from) {
    LARGE_INTEGER now{}, rate{};
    QueryPerformanceCounter(&now);
    QueryPerformanceFrequency(&rate);
    return rate.QuadPart ? static_cast<double>(now.QuadPart - from.QuadPart) * 1000.0 / static_cast<double>(rate.QuadPart) : 0.0;
}

void Tick() {  // render thread
    const uintptr_t p = actors::InGame() ? actors::Player(0) : 0;
    // The stone's model loaded with the level, not at the first sharpening (user, 2026-11-29: "still a small freeze at the sharpening").
    static uintptr_t preloadedFor = 0;
    if (p && p != preloadedFor) {  // (custom_models.cpp keeps it: later calls only find it)
        preloadedFor = p;
        LARGE_INTEGER t0{};
        QueryPerformanceCounter(&t0);
        if (void* model = LoadCustomModel("re9_whetstone")) {
            g_model = model;
            LOG("whetstone: the stone's model loaded with the level (%.1f ms)", MsSince(t0));
        }
    }
    const float frame = p ? KnifeRepairFrame() : -1.0f;
    const bool playing = frame >= 0.0f;
    if (playing && !g_wasPlaying) g_failed = false;  // a new repair: try again
    g_wasPlaying = playing;
    if (!playing || p != g_player) {
        if (g_unit || g_record >= 0) DropCopy();
        if (!playing) return;
    }
    if (frame > kShowTo + 5.0f) {  // the stone put away: nothing more to hold
        if (g_unit) DropCopy();
        return;
    }
    if (!g_unit) {
        LARGE_INTEGER t0{};
        QueryPerformanceCounter(&t0);
        void* model = g_failed ? nullptr : LoadCustomModel("re9_whetstone");
        g_failed = !model;
        if (!model) return;
        g_model = model;
        const double loaded = MsSince(t0);
        uintptr_t unit = 0;
        const int record = MakeItemCopy(p, kKnifeItem, &unit);
        LOG("whetstone: the model %.1f ms, the knife copy %.1f ms", loaded, MsSince(t0) - loaded);
        if (record < 0 || !unit) {
            if (record >= 0) RemoveItemCopy(p, record);
            LOG("whetstone: the knife copy was not made");
            g_failed = true;
            return;
        }
        uint8_t left = 0;
        mem::Read(p + 0x1AF9, left);  // left-handed now (Sheva): the stone in the right hand, its grip turned as a hand's mirror
        float local[16];
        std::memcpy(local, kGrip, sizeof(local));
        if (left == 1)
            for (int row = 0; row < 4; ++row) {
                local[row * 4 + 0] = -local[row * 4 + 0];
                local[row * 4 + 1] = -local[row * 4 + 1];
            }
        g_record = record;
        g_player = p;
        g_unit = unit;
        if (!SetStoneUnit(unit, local, left == 1 ? 8u : 13u)) {
            DropCopy();
            g_failed = true;
            return;
        }
        LOG("whetstone: knife copy %08X (record %d) for the stone, in joint %u", static_cast<unsigned>(unit), record, left == 1 ? 8u : 13u);
    }
    uintptr_t current = 0;
    mem::Read(g_unit + 0xA80, current);
    if (current != reinterpret_cast<uintptr_t>(g_model) && g_setModelCalls < 20) {
        ++g_setModelCalls;
        LARGE_INTEGER t0{};
        QueryPerformanceCounter(&t0);
        const bool ok = SetUnitModel(g_unit, g_model);
        LOG("whetstone: setModel took %.1f ms", MsSince(t0));
        uintptr_t now = 0;
        mem::Read(g_unit + 0xA80, now);
        LOG("whetstone: setModel on %08X (was %08X): %s, now %08X", static_cast<unsigned>(g_unit), static_cast<unsigned>(current),
            ok ? "done" : "FAULT", static_cast<unsigned>(now));
        if (!ok) {
            DropCopy();
            g_failed = true;
            return;
        }
    }
    SetStoneShown(frame >= kShowFrom && frame <= kShowTo);
}
}  // namespace

void RegisterWhetstone() {
    OnFrame(Tick);
    OnRestore([] {
        DropCopy();
        g_model = nullptr;
    });
}
}  // namespace features
