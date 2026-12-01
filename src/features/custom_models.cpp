// Models imported from other games (tools/re9_whetstone.py, tools/import_melee.py write DataDir\models\<name>.mod and its <name>_BM / _NM
// / _MM textures; game data, never in git): copied into nativePC_MT\pawn\wp\re5tp, where the game reads loose files, when missing or
// different, then asked of sResource::Load (RVA 0x48B70, rModel DTI RVA 0xE4B598) as "pawn\wp\re5tp\<name>" and held by the trainer
// until it unloads. A unit wears one through uModel::setModel (VA 0x585F50, thiscall(rModel*), ret 4: releases its old model, frees and
// rebuilds its joints from the new one's).
#include "common/arc.hpp"
#include "common/features.hpp"
#include "common/log.hpp"
#include "common/mem.hpp"

#include <windows.h>
#include <MinHook.h>

#include <cstring>
#include <fstream>
#include <iterator>
#include <map>
#include <string>
#include <vector>

namespace features {
void* NewWeaponModelFor(uintptr_t unit);  // new_weapons.cpp: the model a new weapon's unit wears (nullptr: not one)

namespace {
using ResLoadFn = void*(__fastcall*)(void* mgr, void* edx, void* type, const char* path, unsigned flags);
using ResReleaseFn = void(__fastcall*)(void* res, void* edx);
using SetModelFn = void(__fastcall*)(void* unit, void* edx, void* model);

struct Loaded {
    void* model = nullptr;
    DWORD failedAt = 0;  // a failure is retried after 10 s (the files may come later)
};
std::map<std::string, Loaded> g_models;    // render thread
std::map<std::string, Loaded> g_textures;  // render thread (kept: see LoadCustomTexture)

bool SameFile(const std::wstring& a, const std::wstring& b) {
    std::ifstream fa(a, std::ios::binary), fb(b, std::ios::binary);
    if (!fa || !fb) return false;
    const std::vector<char> da((std::istreambuf_iterator<char>(fa)), {}), db((std::istreambuf_iterator<char>(fb)), {});
    return da == db;
}

bool InstallFiles(const std::string& name, std::initializer_list<const wchar_t*> suffixes) {
    const std::wstring wname(name.begin(), name.end());
    const std::wstring dir = arc::GameDir() + L"\\nativePC_MT\\pawn\\wp\\re5tp";
    CreateDirectoryW((arc::GameDir() + L"\\nativePC_MT\\pawn\\wp").c_str(), nullptr);
    CreateDirectoryW(dir.c_str(), nullptr);
    for (const wchar_t* suffix : suffixes) {
        const std::wstring file = wname + suffix;
        const std::wstring src = logx::DataDir() + L"\\models\\" + file, dst = dir + L"\\" + file;
        if (GetFileAttributesW(src.c_str()) == INVALID_FILE_ATTRIBUTES) {
            LOG("custom models: %ls missing", src.c_str());
            return false;
        }
        if (SameFile(src, dst)) continue;
        if (!CopyFileW(src.c_str(), dst.c_str(), FALSE)) {
            LOG("custom models: copy to %ls failed (%lu)", dst.c_str(), GetLastError());
            return false;
        }
        LOG("custom models: %ls installed", dst.c_str());
    }
    return true;
}
void* LoadResource(void* mgr, uintptr_t dti, const char* path) {  // no C++ object here: __try
    __try {
        return reinterpret_cast<ResLoadFn>(mem::Rva(0x48B70))(mgr, nullptr, mem::Rva(dti), path, 1);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return nullptr;
    }
}
}  // namespace

void* LoadCustomModel(const char* name) {  // render thread
    Loaded& slot = g_models[name];
    if (slot.model) return slot.model;
    if (slot.failedAt && GetTickCount() - slot.failedAt < 10000) return nullptr;
    slot.failedAt = 0;
    void* mgr = nullptr;
    if (!InstallFiles(name, { L".mod", L"_BM.tex", L"_NM.tex", L"_MM.tex" }) || !mem::Read(reinterpret_cast<uintptr_t>(mem::Rva(0xE34580)), mgr) ||
        !mgr) {
        slot.failedAt = GetTickCount() | 1;
        return nullptr;
    }
    const std::string path = std::string("pawn\\wp\\re5tp\\") + name;
    void* res = LoadResource(mgr, 0xE4B598, path.c_str());
    uint32_t state = 0;
    if (!res || !mem::Read(reinterpret_cast<uintptr_t>(res) + 0x4C, state) || !(state & 1) || (state & 0x10)) {
        if (res) reinterpret_cast<ResReleaseFn>(mem::Rva(0x4F3E0))(res, nullptr);
        LOG("custom models: %s not loaded (state %08X)", path.c_str(), state);
        slot.failedAt = GetTickCount() | 1;
        return nullptr;
    }
    uint32_t joints = 0, primitives = 0;
    mem::Read(reinterpret_cast<uintptr_t>(res) + 0x64, joints);
    mem::Read(reinterpret_cast<uintptr_t>(res) + 0x74, primitives);
    LOG("custom models: %s loaded at %p (%u joints, %u primitives)", path.c_str(), res, joints, primitives);
    slot.model = res;
    return res;
}

// A texture of DataDir\models (<name>.tex: the new weapons' icons), "pawn\wp\re5tp\<name>" (rTexture DTI RVA 0xE4A7E4). Never released:
// the game's GUI cells keep the textures they were given.
void* LoadCustomTexture(const char* name) {  // render thread
    Loaded& slot = g_textures[name];
    if (slot.model) return slot.model;
    if (slot.failedAt && GetTickCount() - slot.failedAt < 10000) return nullptr;
    slot.failedAt = 0;
    void* mgr = nullptr;
    if (!InstallFiles(name, { L".tex" }) || !mem::Read(reinterpret_cast<uintptr_t>(mem::Rva(0xE34580)), mgr) || !mgr) {
        slot.failedAt = GetTickCount() | 1;
        return nullptr;
    }
    const std::string path = std::string("pawn\\wp\\re5tp\\") + name;
    void* res = LoadResource(mgr, 0xE4A7E4, path.c_str());
    uint32_t state = 0;
    if (!res || !mem::Read(reinterpret_cast<uintptr_t>(res) + 0x4C, state) || !(state & 1) || (state & 0x10)) {
        LOG("custom models: texture %s not loaded (state %08X)", path.c_str(), state);
        slot.failedAt = GetTickCount() | 1;
        return nullptr;
    }
    LOG("custom models: texture %s loaded at %p", path.c_str(), res);
    slot.model = res;
    return res;
}

// uModel::setModel hooked (the game's own calls, its thread): a new weapon's unit asking for its base knife's model gets its own.
SetModelFn g_setModel = nullptr;
bool g_setModelHooked = false;

void __fastcall HookSetModel(void* unit, void* edx, void* model) {
    if (model)
        if (void* ours = NewWeaponModelFor(reinterpret_cast<uintptr_t>(unit))) model = ours;
    g_setModel(unit, edx, model);
}

bool EnsureSetModelHook() {
    if (g_setModelHooked) return true;
    uint8_t* const target = mem::Rva(0x185F50);
    const uint8_t expected[] = { 0x8B, 0x44, 0x24, 0x04, 0x6A, 0x01, 0x50, 0xE8 };
    if (!mem::IsGameCode(target, sizeof(expected)) || std::memcmp(target, expected, sizeof(expected)) != 0) {
        LOG("custom models: setModel: unexpected bytes %s", mem::Hex(target, sizeof(expected)).c_str());
        return false;
    }
    MH_STATUS st = MH_CreateHook(target, reinterpret_cast<void*>(&HookSetModel), reinterpret_cast<void**>(&g_setModel));
    if (st != MH_OK && st != MH_ERROR_ALREADY_CREATED) return false;
    st = MH_EnableHook(target);
    g_setModelHooked = st == MH_OK || st == MH_ERROR_ENABLED;
    LOG("custom models: setModel hook %s", g_setModelHooked ? "installed" : "FAILED");
    return g_setModelHooked;
}

bool SetUnitModel(uintptr_t unit, void* model) {
    __try {
        reinterpret_cast<SetModelFn>(mem::Rva(0x185F50))(reinterpret_cast<void*>(unit), nullptr, model);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

void RegisterCustomModels() {
    OnRestore([] {
        for (auto& [name, slot] : g_models)
            if (slot.model) reinterpret_cast<ResReleaseFn>(mem::Rva(0x4F3E0))(slot.model, nullptr);
        g_models.clear();
    });
}
}  // namespace features
