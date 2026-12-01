#pragma once

struct IDirect3DDevice9;
struct ImDrawList;
struct ImDrawCmd;

namespace overlay {
void OnPresent(IDirect3DDevice9* device);       // once per frame: input, features, menu
void OnReset(IDirect3DDevice9* device, bool before);
bool IsOpen();
bool BlocksGameInput();
void RequestShutdown();  // any thread; the render thread performs it on the next Present
bool ShutdownDone();
// Screen effects drawn by the HUD callbacks (perfect_dodge.cpp's RE3 flash): WantSceneCopy (render thread) asks for this frame's
// picture as the game drew it, copied once before the HUD is drawn (a GPU copy, no wait); SceneCopy is its ImGui texture id, 0
// when it was not asked or failed. AdditiveBlend: an ImDrawList callback turning additive blending on for the next draws
// (ImDrawCallback_ResetRenderState puts ImGui's back).
void WantSceneCopy();
unsigned long long SceneCopy();
void AdditiveBlend(const ImDrawList* list, const ImDrawCmd* cmd);
}
