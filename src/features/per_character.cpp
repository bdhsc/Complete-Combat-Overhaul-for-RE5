// The melee swap page per character (user, 2026-11-11: "I would like the melee swap, as the free melee, to have a sub-tab per character:
// for example swap the Head Flash of Chris only and not Josh's, accept the beta animations on Sheva only and not Chris, or allow the solo
// combos with Wesker only - so every option of the melee swap page duplicated per character, applied to the played character only;
// create the tabs of RE6's characters too, since we said we would make them playable next").
//
// Every option of the page (category "Mêlée") gets a copy per character ("<id>@<character>", category "Mêlée · <character>"). The
// original stays the one that acts on the game, hidden ("Mêlée (global)"): when player 1's character changes (Player1SettingsRow), his
// copies' states are given to the originals (toggles set, choices chosen, sliders' values); a copy of the character playing now acts at
// once when it is changed, the others are only kept. The copies start from the original's saved state (settings.ini), so nothing changes
// until the user sets one. "Animations de X" (already one per character) go to X's tab. Wesker's dash options are copied per character
// like the others (user, 2026-11-11: "the free melee can start the dash whatever the character").
// The imported characters have their own copies too (user, 2026-11-30: "the imported characters use Chris for the men and Jill for the
// women: I may want Chris with Chris's animations but Leon with Leon's"; settings_rows.hpp): their copies start as their base character's
// saved ones (what they used until then), and are theirs once player 1 plays them (their model given at the load).
//
// The Combat page the same way (user, 2026-11-30: "all these options per character too - you can move them into Combat, since most of the
// combat options must be per character as well"): its options (dying, grabs, escapes...; not player 2's nor the friendly fire, which are
// about the other player, nor its actions) and the Player page's shots, movement, postures, ground getups and stamina, moved there, each in
// a section of the character's tab ("<section> · <character>", settings_rows.hpp kCombatSections). Their ids are unchanged: the originals
// keep acting on the game, hidden in "Combat (global)".
//
// A change made on an original itself (its old shortcut, the test bridge's "on <id>" / "value <id>") goes to the playing character's copy.
#include "common/actors.hpp"
#include "common/features.hpp"
#include "common/game.hpp"
#include "common/hotkeys.hpp"
#include "common/log.hpp"
#include "common/settings.hpp"
#include "features/settings_rows.hpp"

#include <windows.h>

#include <cstring>
#include <string>
#include <utility>
#include <vector>

namespace features {
namespace {
constexpr int kGameRows = 8;  // the game's characters (Player1CharacterIndex)

struct Group {
    Feature* orig = nullptr;
    std::vector<Feature*> copies;  // one per settings row
    // The original's state as last given to it or seen: what differs next frame was set on the original itself.
    bool seenWanted = false;
    float seenValue = 0;
    bool seenSub = false;
};
std::vector<Group> g_groups;
int g_current = -1;  // the settings row whose copies the originals hold

std::string IniGet(const wchar_t* section, const std::string& key, const char* fallback) {
    const std::wstring path = logx::DataDir() + L"\\settings.ini";
    wchar_t wkey[256]{}, wfallback[64]{}, buf[256]{};
    MultiByteToWideChar(CP_UTF8, 0, key.c_str(), -1, wkey, 256);
    MultiByteToWideChar(CP_UTF8, 0, fallback, -1, wfallback, 64);
    GetPrivateProfileStringW(section, wkey, wfallback, buf, 256, path.c_str());
    char out[512]{};
    WideCharToMultiByte(CP_UTF8, 0, buf, -1, out, sizeof(out), nullptr, nullptr);
    return out;
}

bool Available(const Feature& f) { return !f.available || f.available(); }
// A value kept per character: a slider's or a colour's (a choice's index is given through choose).
bool HasValue(const Feature& f) { return f.color || (f.kind != Kind::Choice && f.valueMax > f.valueMin); }

void Seen(Group& g) {
    g.seenWanted = g.orig->wanted;
    g.seenValue = g.orig->value;
    g.seenSub = g.orig->sub;
}

// The copy `c` of `g` given to its original (the character playing now).
void Apply(Group& g, const Feature& c) {
    Feature& o = *g.orig;
    if (HasValue(o)) o.value = c.value;
    if (o.subLabel) o.sub = c.sub;
    if (o.kind == Kind::Toggle) {
        o.wanted = c.wanted;
        if (o.enabled != c.wanted && Available(o)) {
            const bool ok = o.set ? o.set(c.wanted) : true;
            if (ok) o.enabled = c.wanted;
        }
    } else if (o.kind == Kind::Choice) {
        const int want = static_cast<int>(c.value);
        o.value = c.value;
        if (o.applied != want && Available(o) && o.choose && o.choose(want)) o.applied = want;
    }
    Seen(g);
}

int Current() { return actors::InGame() ? Player1SettingsRow() : -1; }

void Tick() {
    const int now = Current();
    if (now >= 0 && now < SettingsRowCount() && now != g_current) {
        g_current = now;
        for (Group& g : g_groups)
            if (now < static_cast<int>(g.copies.size())) Apply(g, *g.copies[now]);
        LOG("per character: %s's settings applied (%zu options)", SettingsRowName(now), g_groups.size());
    }
    if (g_current < 0) return;
    for (Group& g : g_groups) {
        if (g_current >= static_cast<int>(g.copies.size())) continue;
        Feature& o = *g.orig;
        Feature& c = *g.copies[g_current];
        bool save = false;
        // Switched on the original itself (its shortcut, the bridge, its own code): the copy follows.
        if (o.kind == Kind::Toggle && o.wanted != g.seenWanted && c.wanted != o.wanted) {
            c.wanted = o.wanted;
            c.enabled = o.wanted;
            save = true;
        }
        if (o.value != g.seenValue) {  // a value or a choice set on the original
            if (c.value != o.value) {
                c.value = o.value;
                save = true;
            }
            if (o.kind == Kind::Choice) c.applied = o.applied;
        } else if (HasValue(o) && o.value != c.value) {
            o.value = c.value;  // the copy's slider moved: the option reads its own value
        }
        if (o.subLabel) {
            if (o.sub != g.seenSub) {
                if (c.sub != o.sub) {
                    c.sub = o.sub;
                    save = true;
                }
            } else if (o.sub != c.sub) {
                o.sub = c.sub;
            }
        }
        if (o.holdKey) {  // a key held, read by the option from its own binding
            o.hotkey = c.hotkey;
            o.hotkey2 = c.hotkey2;
        }
        if (save) settings::SaveFeature(c);
        Seen(g);
    }
}

// One copy of each option per settings row, in "<prefix> · <row name>"; the originals hidden in `hidden`.
void CopyPerRow(const std::vector<std::pair<Feature*, std::string>>& options, const char* hidden) {
    const int rows = SettingsRowCount();
    for (const auto& [f, prefix] : options) {
        Group g;
        g.orig = f;
        // Its saved state, the copies' start.
        const bool savedOn = IniGet(L"enabled", f->id, f->defaultOn ? "1" : "0") == "1";
        char def[32];
        sprintf_s(def, f->color ? "%.0f" : "%g", f->value);
        const float savedValue = static_cast<float>(atof(IniGet(L"values", f->id, def).c_str()));
        const bool savedSub = f->subLabel && IniGet(L"values", f->id + ".sub", f->sub ? "1" : "0") == "1";
        const std::string savedKey = hotkeys::Serialize(f->defaultHotkey);
        for (int w = 0; w < rows; ++w) {
            Feature c;
            c.id = f->id + "@" + SettingsRowKey(w);
            c.name = f->name;
            c.help = f->help;
            c.category = prefix + " · " + SettingsRowName(w);
            c.kind = f->kind;
            Feature* orig = f;
            const int who = w;
            // Another character's copy is only kept: settable whenever the game is supported (its original may depend on the
            // playing character's other options).
            c.available = [orig, who] { return who != g_current ? game::IsSupported() : Available(*orig); };
            // A shortcut on a copy acts for its character only (one key may be bound on several characters' copies).
            c.hotkeyIgnored = [orig, who] { return who != g_current || (orig->hotkeyIgnored && orig->hotkeyIgnored()); };
            // An imported character's copy starts as its base character's copy was saved (else the original's).
            bool on = savedOn;
            float value = savedValue;
            bool sub = savedSub;
            std::string key = f->holdKey ? IniGet(L"hotkeys", f->id, savedKey.c_str()) : std::string();
            if (w >= kGameRows) {
                const std::string base = f->id + "@" + SettingsRowKey(SettingsRowBase(w));
                on = IniGet(L"enabled", base, savedOn ? "1" : "0") == "1";
                char saved[32];
                sprintf_s(saved, f->color ? "%.0f" : "%g", savedValue);
                value = static_cast<float>(atof(IniGet(L"values", base, saved).c_str()));
                if (f->subLabel) sub = IniGet(L"values", base + ".sub", savedSub ? "1" : "0") == "1";
                if (f->holdKey) key = IniGet(L"hotkeys", base, key.c_str());
            }
            c.value = (value >= f->valueMin && value <= f->valueMax) || f->color ? value : f->value;
            c.valueMin = f->valueMin;
            c.valueMax = f->valueMax;
            c.valueFormat = f->valueFormat;
            c.negativeText = f->negativeText;
            c.valueStep = f->valueStep;
            c.color = f->color;
            c.choices = f->choices;
            c.choiceOrder = f->choiceOrder;
            c.defaultOn = on;
            c.holdKey = f->holdKey;
            c.subLabel = f->subLabel;
            c.sub = sub;
            if (f->holdKey) c.hotkey = hotkeys::Parse(key);
            if (f->kind == Kind::Toggle) {
                c.set = [orig, who](bool on) {
                    if (who != g_current) return true;  // kept for that character
                    orig->wanted = on;
                    if (orig->enabled == on) return true;
                    const bool ok = orig->set ? orig->set(on) : true;
                    if (ok) orig->enabled = on;
                    return ok;
                };
            } else {
                c.choose = [orig, who](int index) {
                    if (who != g_current) return true;
                    orig->value = static_cast<float>(index);
                    if (orig->applied == index) return true;
                    const bool ok = orig->choose && orig->choose(index);
                    if (ok) orig->applied = index;
                    if (!ok && !orig->lastError.empty()) LOG("per character: %s refused for %s: %s", orig->id.c_str(), SettingsRowName(who),
                                                            orig->lastError.c_str());
                    return ok;
                };
            }
            g.copies.push_back(&Add(std::move(c)));
        }
        f->category = hidden;  // hidden: the copies show it
        Seen(g);
        g_groups.push_back(g);
    }
}

bool Copied(const Feature& f) {
    if (f.kind == Kind::Action || f.id.rfind("test.", 0) == 0) return false;  // no state to keep per character
    return f.id.find('@') == std::string::npos;
}

void RegisterMelee() {
    // The originals of the page, as registered (copies are added below: take the list first).
    std::vector<std::pair<Feature*, std::string>> page;
    int moved = 0;
    for (Feature* f : List()) {
        if (f->category != "Mêlée") continue;
        // Already one per character: to its character's tab.
        bool placed = false;
        for (int w = 0; w < kGameRows && !placed; ++w)
            if (f->id == "char.anims_" + SettingsRowKey(w)) {
                f->category = std::string("Mêlée · ") + SettingsRowName(w);
                placed = true;
            }
        if (placed) {
            ++moved;
            continue;
        }
        if (Copied(*f)) page.push_back({ f, "Mêlée" });  // the others left where they are
    }
    CopyPerRow(page, "Mêlée (global)");
    LOG("per character: %zu melee swap options per character (%d characters), %d moved to their character's tab", page.size(),
        SettingsRowCount(), moved);
}

void RegisterCombat() {
    // The Combat page's options about player 1 (player 2's and the friendly fire stay common: they are about the other player - user,
    // 2026-11-30: "these three options can be in Combat's Commun" - only those three: no pickup, no revive, no grab rescue).
    static constexpr const char* kCommon[] = { "combat.p2_no_attack", "combat.p2_no_turret", "combat.friendly_fire", "combat.p2_no_pickup",
                                               "combat.p2_no_revive", "combat.p2_no_grab_rescue" };
    // The Player page's options moved into the Combat page, by section (kCombatSections), in the order they are shown.
    struct Moved {
        const char* id;
        int section;
    };
    static constexpr Moved kMoved[] = {
        { "player.quick_shot", 1 },
        { "player.quick_shot_re6", 1 },
        { "player.quick_shot_window", 1 },
        { "player.re9_quick_shot", 1 },
        { "player.quick_shot_state", 1 },
        { "player.re6_locomotion", 2 },
        { "player.re6_locomotion_game_walk", 2 },
        { "player.re6_locomotion_game_run", 2 },
        { "player.re6_locomotion_game_sprint", 2 },
        { "player.aim_walk", 2 },
        { "player.action_run", 2 },
        { "player.aim_run", 2 },
        { "player.toggle_run", 2 },
        { "player.sprint", 2 },
        { "player.low_ready_re6", 3 },
        { "player.re9_close_aim", 3 },
        { "player.re9_draw_after_struggle", 3 },
        { "player.acrobatic_getup", 4 },
        { "player.ground_back_roll", 4 },
        { "player.ground_getup_style", 4 },
    };
    std::vector<std::pair<Feature*, std::string>> options;
    for (Feature* f : List()) {
        if (f->category != "Combat" || !Copied(*f)) continue;
        bool common = false;
        for (const char* id : kCommon) common = common || f->id == id;
        if (!common) options.push_back({ f, kCombatSections[0] });
    }
    for (const Moved& m : kMoved) {
        Feature* f = Find(m.id);
        if (f && Copied(*f)) options.push_back({ f, kCombatSections[m.section] });
        else LOG("per character: %s not found for the Combat page", m.id);
    }
    // The stamina, every option of it on the Player page (its colour is a display option).
    for (Feature* f : List())
        if (f->category == "Joueur" && f->id.rfind("player.stamina", 0) == 0 && Copied(*f)) options.push_back({ f, kCombatSections[5] });
    CopyPerRow(options, "Combat (global)");
    LOG("per character: %zu Combat options per character", options.size());
}
}  // namespace

void RegisterPerCharacterMelee() {
    RegisterMelee();
    RegisterCombat();
    OnFrame(Tick);
}
}  // namespace features
