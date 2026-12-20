#pragma once

#include <cstdint>
#include <string>

#include <SDL3/SDL_events.h>

struct CpuContext;

// Dev menu (F8): teleport to any scene, save spots (scene + position + yaw) and teleport back to them.
// Shipped in every build, active only with [game] dev_tools = true (the launcher's Developer tools option).
namespace no100f_devmenu {
// [game] dev_tools, read once.
bool Enabled() noexcept;
// Reimagined, the experimental new look ([game] reimagined, F10 > Game): on or off for this run, and switching it
// (at once; the levels without a light file look as made either way). Game thread.
bool ReimaginedOn() noexcept;
void SetReimagined(bool on) noexcept;
// Reimagined quality (0 low, 1 medium, 2 high): this run's, and F10's row changing it at once (the row saves it).
int ReimaginedQuality() noexcept;
void SetReimaginedQuality(int level) noexcept;
// settingsOpen: F10 is open (LB is its page switch there, so it doesn't toggle the menu).
void HandleSdlEvent(const SDL_Event& event, bool settingsOpen) noexcept;
// Called from settings_overlay::Draw (game thread, once per GXCopyDisp, inside the ImGui frame).
void Draw() noexcept;
bool IsOpen() noexcept;
// The "where" command's answer ("h001 -19.315 0.060 16.083 yaw 90.0"), or why there is none. Game thread.
std::string WhereText();
// Game input is held: menu open and focused (click the game or press LB to move with it open), or free camera on.
bool BlocksInput() noexcept;
// Free camera: called from the RwCameraBeginUpdate override with the camera about to render.
void ApplyFreecam(uint32_t camera, CpuContext* ctx);
// Reimagined's campfire: its rocks stop Scooby unless he jumps over them, its flames hurt him. Called from the same
// override (the main camera only), so the frame draws him where he ends up. Every game, not only with the dev tools.
void UpdateCampfire(uint32_t camera, CpuContext* ctx);
// Pad 1 buttons (PAD_BUTTON_*) held by the "devmenu_press.txt" file command or the Skip button, ORed in by PADRead.
uint16_t PressedButtons() noexcept;
} // namespace no100f_devmenu
