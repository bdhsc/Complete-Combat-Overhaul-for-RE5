#pragma once
#include "common/hotkeys.hpp"

namespace features { struct Feature; }

// %LOCALAPPDATA%\RE5TrainerPlus\settings.ini
namespace settings {
struct Ui {
    hotkeys::Binding menuKey{ 0x2D };  // Insert
    float x = 60, y = 60;
    float w = 0, h = 0;  // menu window size (0 = default size for the menu scale)
    float scale = 1.0f;
    bool autoScale = true;
    bool toasts = true;
    std::string language = "en";  // i18n.hpp: "fr" / "en" / "es"
};

Ui& UiSettings();
// The release's default settings (user, 2026-11-25: "the settings I have in the trainer now as the defaults"): every file of
// DataDir\defaults (the loader copies the release's data\defaults there) copied into DataDir when that file is not there yet - a first
// install starts with them, an existing one keeps its own. Called before the features register (they read their ini files then).
void InstallDefaults();
void Load();                                  // after features are registered
void SaveFeature(const features::Feature& f);
void SaveUi();
// A copy of settings.ini in DataDir\backups\settings_<date>_<why>.ini, the 40 newest kept (user, 2026-11-30: Chris's melee swaps lost,
// no copy to bring them back). Made when the trainer starts and when it unloads.
void Backup(const char* why);
}
