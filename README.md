# Complete Combat Overhaul for RE5 — v2.3 source

Source code for **Complete Combat Overhaul for RE5**, the Resident Evil 5 mod/trainer published by **bdhsc**. The executable and internal project names remain RE5 Trainer+. This repository provides the C/C++ implementation and build instructions for code review, including Nexus Mods' manual safety review.

Supported game: **Resident Evil 5 / Gold Edition on Steam, `re5dx9.exe` 1.0.0.129, DirectX 9, 32-bit**. Intended for solo/offline use.

Source snapshot updated **2 December 2026** from the current development project for the v2.3 publication. See [SOURCE_SNAPSHOT.json](SOURCE_SNAPSHOT.json) for file hashes. Public builds use `RE5TP_PUBLIC=ON` to hide research diagnostics and options requiring another modder's files.

## Downloads

Choose one ZIP on the [latest release page](https://github.com/bdhsc/Complete-Combat-Overhaul-for-RE5/releases/latest):

- **Full**: `Complete-Combat-Overhaul-for-RE5-v2.3.zip` — includes RE Engine character models (about 485 MB).
- **Lite**: `Complete-Combat-Overhaul-for-RE5-v2.3-Lite-No-RE-Engine.zip` — excludes RE Engine character models (about 196 MB), retaining RE6 and original RE4 characters. This package omits the model data; it is not a different code branch.

Both packages provide the v2.3 trainer. RE Engine models are experimental and still being improved. The source repository contains code, not the playable runtime data. Download a release ZIP to play.

Current features include imported RE6/RE4/RE Engine characters, per-character combat and parry settings, melee replacements and combos, knife escapes and perfect parries, dual wielding, RE9 aiming/reticles, Mercenaries loadouts, and on-foot Ndesu. Local co-op and imported models remain works in progress.

## Build

See [BUILDING.md](BUILDING.md) for prerequisites and complete instructions. With Visual Studio 2026, C++ desktop tools, the Windows SDK and CMake installed:

```powershell
cmake -S . -B build -G "Visual Studio 18 2026" -A Win32 -DRE5TP_PUBLIC=ON
cmake --build build --config Release --target RE5Trainer RE5TrainerLoader
```

Outputs: `build/Release/RE5Trainer.dll` and `build/Release/RE5TrainerLoader.exe`.

## What the loader and DLL do

- The loader searches running processes for `re5dx9.exe` and loads the trainer DLL into that process using Windows process-memory and remote-thread APIs. See `src/loader/loader.cpp`.
- The DLL hooks supported game functions and Direct3D 9 / DirectInput to implement the menu, shortcuts and gameplay changes. MinHook handles function hooks; Dear ImGui draws the menu.
- The loader copies its DLL and optional runtime data to `%LOCALAPPDATA%\RE5TrainerPlus`. Settings, logs, diagnostic files and the local test bridge are stored there.
- The loader supports unloading a previous trainer instance through local Windows events before loading a new copy.
- Injection and memory patching are intentional trainer functionality and may contribute to heuristic detections. This explanation is not an antivirus verdict or a guarantee of safety; the release should be reviewed on its merits.

See [SECURITY_REVIEW.md](SECURITY_REVIEW.md) for review entry points and [RELEASE_SHA256.txt](RELEASE_SHA256.txt) for hashes of the v2.3 binaries in the local release archive used to prepare this source snapshot.

## Scope

First-party source and the top-level build configuration are copied without gameplay changes from the current working project on 2 December 2026. Relevant vendored library sources and their notices are included. Private Git history, development notes, research scripts, binary memory dumps, saved games, generated build files, compiled releases and game animation/audio assets are excluded.

The source compiles without the external game animation/audio data. Imported animation and audio features require the corresponding runtime data distributed separately with the mod; that data is not recreated by compiling this repository. Do not expect a byte-for-byte match between a fresh build and the uploaded binaries: compiler versions, build paths and build metadata can differ.

## Credits and licensing

- Inspired by the Ultimate Trainer by Raz0r & Dante.
- Developed with assistance from Claude (Anthropic).
- Dear ImGui: MIT. MinHook: BSD 2-Clause. See their `LICENSE.txt` files and `THIRD_PARTY_LICENSES.txt`.
- Resident Evil, its characters and original game assets belong to Capcom. No game animation/audio binaries are included here.

No new license is assigned to the author's original source in this publication. Public visibility permits inspection; it does not by itself grant general reuse rights. Third-party components retain their existing licenses.
