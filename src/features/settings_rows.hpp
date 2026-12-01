#pragma once
// Per-character settings rows (swaps.cpp). User, 2026-11-30: "attribute the abilities to the characters by the character chosen: today
// the melee swaps, the counters, the blows and the dodges go to the native characters only, the imported ones use Chris's for the men and
// Jill's for the women - I may want Chris with Chris's animations but Leon with Leon's". Rows 0-7 are the game's characters
// (Player1CharacterIndex: Chris, Sheva, Jill, Wesker, Josh, Excella, Barry, Rebecca), then one row per imported character (re6_chars.cpp's
// list, the same in both builds since 2026-12-02), player 1's being the imported one once its model is the one played.
#include <functional>
#include <string>

namespace features {
constexpr int kMaxSettingsRows = 40;
int SettingsRowCount();                 // 8 + the imported characters
int Player1SettingsRow();               // the row of the character player 1 plays now
const char* SettingsRowName(int row);   // "Chris", ... "Leon (RE4)"
std::string SettingsRowKey(int row);    // "chris", ... "imp_re4leon": the option ids' suffix
bool SettingsRowFemale(int row);
int SettingsRowBase(int row);           // the game's row a character is played on (an imported woman on Jill, a man on Chris)
// The saved state of an option (settings.ini): an imported character's options start as its base character's were (until 2026-11-30 it
// used them).
float SavedSettingValue(const std::string& id, float fallback);
bool SavedSettingOn(const std::string& id, bool fallback);
// A check box per settings row (the per-character tables' columns, swaps.cpp DrawCharacterChoices): the options <prefix><row key> named
// "<name> · <row name>", each started at a former single option's saved state (user, 2026-12-01: the parry options moved into the
// per-character table "so I can turn them on for some and not for others"). set(row, on).
void AddPerCharacterToggle(const std::string& prefix, const std::string& name, const std::string& help, const std::string& category,
                           const std::string& formerId, bool formerDefault, std::function<bool(int, bool)> set);
// The Combat page per character (user, 2026-11-30; per_character.cpp): its sections, each option of one in the category
// "<section> · <row name>" (the first: the page's own options, then the Player page's shots, movement, postures, ground getups, stamina).
inline constexpr const char* kCombatSections[] = { "Combat", "Combat : tir", "Combat : déplacement", "Combat : postures",
                                                   "Combat : au sol", "Combat : endurance" };
}  // namespace features
