#pragma once
#include "common/hotkeys.hpp"

#include <functional>
#include <string>
#include <vector>

namespace features {

enum class Kind {
    Toggle,  // on/off: set(bool) once, tick() every frame while on
    Action,  // one-shot: run()
    Choice,  // pick one of `choices` (combo box); choose(index) applies it, index 0 = game default
};

struct Feature {
    std::string id;        // stable key for the ini ("ammo.reload_no_reserve")
    std::string name;      // shown in the overlay (French)
    std::string help;      // tooltip
    std::string category;  // overlay tab
    Kind kind = Kind::Toggle;

    std::function<bool(bool)> set;   // Toggle: apply/restore, return success
    std::function<void()> tick;      // Toggle: per-frame work while enabled (freezes)
    std::function<bool()> run;       // Action
    std::function<bool()> available; // false = greyed out (unsupported build, not in game...)
    std::function<bool(int)> choose; // Choice: apply choice index (0 = restore the game default)
    // The shortcut does nothing (no toast) while this answers true: one key shared by two options used in different
    // places (user, 2026-10-27: the belt lamp out of the inventory, the knife to the sheath in it).
    std::function<bool()> hotkeyIgnored;
    // Action: it acts for ShortcutPlayer() (player 2's own shortcuts in local co-op); without it, a shortcut of player 2's device does
    // nothing (it would act for player 1).
    bool anyPlayer = false;

    // Optional value shown as a slider next to the option (size, speed, score...). Persisted.
    float value = 0;
    float valueMin = 0;
    float valueMax = 0;  // valueMax > valueMin enables the slider
    const char* valueFormat = "%.2f";
    // Shown instead of the value while it is below 0 (user, 2026-11-09: a dodge's stamina slider at its lowest = "the refill held only").
    const char* negativeText = nullptr;
    float valueStep = 0;  // step of the +/- hotkeys (0 = automatic: about 1/50 of the range, rounded to 1-2-5)
    bool color = false;   // `value` is a colour 0xRRGGBB, shown as a colour picker (no slider); persisted exactly

    std::vector<std::string> choices;  // Choice: labels; the selected index is stored in `value`
    // Choice: the order the list shows them in (indices into `choices`, -1 a separator); empty = as listed. The stored index stays
    // the label's own (the melee swaps grouped by character without changing the saved choices).
    std::vector<int> choiceOrder;

    hotkeys::Binding hotkey;
    hotkeys::Binding hotkey2;  // a second shortcut (user, 2026-10-23: one for the keyboard, one for the pad)
    hotkeys::Binding hotkeyUp, hotkeyDown;  // sliders: raise / lower the value by one step
    hotkeys::Binding defaultHotkey;
    int applied = 0;          // Choice: index currently applied in the game
    bool enabled = false;
    bool wanted = false;      // persisted state; re-applied when it becomes available
    std::string lastError;
    bool defaultOn = false;   // Toggle enabled when settings.ini has no entry yet
    bool holdKey = false;     // the hotkey is a key held to act (read by the feature), not a toggle
    // A second checkbox on the option's row, after its slider (user, 2026-11-12: "a checkbox on the same option": the sprint's cost "only
    // in strict mode"); null = none. Persisted ([values] <id>.sub); the option reads `sub`.
    const char* subLabel = nullptr;
    bool sub = false;
};

const std::vector<Feature*>& List();  // registration order
Feature& Add(Feature f);
Feature* Find(const std::string& id);

// Called from the render thread.
bool SetEnabled(Feature& f, bool on);   // shows a toast
bool Trigger(Feature& f);               // Action, toggle flip, or next choice; shows a toast
// Local co-op (user, 2026-11-19: "the pad's shortcuts for the player on the pad, the keyboard's for the player on the keyboard; with one
// player alone, every shortcut is player 1's as now"): the player a shortcut's action is for - 0 player 1, 1 player 2 - while it runs
// (0 otherwise: the menu, the bridge). The game side tells who uses the keyboard (and mouse) and who the pad (its pad keys).
int ShortcutPlayer();
void SetShortcutDeviceOwner(int (*owner)(bool padKey));
bool Choose(Feature& f, int index);     // Choice: select + apply (or defer until available)
bool HasSlider(const Feature& f);       // a value slider with +/- hotkeys (not the combo-box index of a Choice)
void StepValue(Feature& f, int direction);  // +/- hotkey: one step, enables a toggle, shows a toast
void RestoreAll();                      // undo every toggle and choice (before unloading)
void RequestStop();                     // any thread: an unload is coming, nothing more is applied
bool Stopping();                        // that unload asked (a hook into this DLL is never made any more)
void Frame();                           // hotkeys, ticks, deferred re-apply
void OnFrame(std::function<void()> task);  // extra work run every frame (always, not tied to an option)
void OnFrameFirst(std::function<void()> task);  // the same, before every other frame task
void OnHud(std::function<void()> draw);    // drawn every frame inside the ImGui frame, menu open or not
// What the trainer draws over the game, hidden with the game's own (user, 2026-11-12: "hide the HUD forgets the trainer's HUD, knife and
// durability, stamina; hide the action buttons forgets the trainer's interactions, the dying bar, the escapes' bar and instructions"):
// Hud with "Masquer le HUD", Prompt with "Masquer les boutons d'action", Crosshair with "Masquer le viseur".
enum class HudKind { Always, Hud, Prompt, Crosshair };
void OnHud(HudKind kind, std::function<void()> draw);
// The trainer's prompts in the local co-op split screen (user, 2026-11-24: "every prompt of the trainer must show in the right part of the
// screen and be pressed by the player concerned"): a Prompt drawer is drawn as for the whole screen and what it drew is put into its player's
// part (scaled to it). OnHud's are player 1's (his part); OnHudPerPlayer's are drawn once a player, PromptPlayer() telling whose (0 / 1;
// out of the split screen once, for player 1). The parts come from the game side (camera.cpp SplitViewport).
void OnHudPerPlayer(HudKind kind, std::function<void()> draw);
int PromptPlayer();
void SetHudParts(bool (*part)(int who, float& x, float& y, float& w, float& h));
void DrawHud();                            // overlay: runs the OnHud callbacks
// The trainer's Hud / Prompt pieces hidden for a while (ndesu_foot.cpp: the Ndesu's first kneel's cutscene lays the game's HUD out as in
// co-op, the trainer's pieces stood at the wrong places - user, 2026-11-22).
void SuppressTrainerHud(bool on);
void OnRestore(std::function<void()> task);  // extra cleanup run by RestoreAll (unload)

// Custom overlay tab drawn with ImGui by a feature module (inventory editor...), after the option tabs.
struct Panel {
    std::string tab;
    std::function<void()> draw;
    std::vector<std::string> categories;  // options of these categories are shown inside the panel, no tab of their own
    bool ownScroll = false;  // the panel scrolls its content itself, below the sub-tabs it keeps in view
    bool inPlace = false;    // its tab where its first category's tab was (not after the category tabs)
};
void AddPanel(const std::string& tab, std::function<void()> draw, std::vector<std::string> categories = {},
              bool ownScroll = false, bool inPlace = false);
const std::vector<Panel>& Panels();
// The option table of one category, drawn by the overlay (for panels that host a category).
void SetOptionsDrawer(std::function<void(const std::string& category)> drawer);
void DrawOptions(const std::string& category);
void DrawOption(const std::string& id);  // one option's row, in the same table (a page that shows it once more)
// One button of a feature's shortcut (`second`: its 2nd shortcut; `hold`: the key to hold, else the key), drawn by the
// overlay, for panels with a table of their own (the free melee's).
void SetKeyButtonDrawer(std::function<void(Feature& f, bool second, bool hold)> drawer);
void DrawKeyButton(Feature& f, bool second, bool hold);

// Short on-screen messages ("Munitions sans réserve : ACTIVÉ").
void Toast(const std::string& text, bool ok = true);
struct ToastLine { std::string text; bool ok; unsigned long long until; };
const std::vector<ToastLine>& Toasts();

void RegisterAll();  // defined in features/*.cpp aggregator (dllmain)
}
