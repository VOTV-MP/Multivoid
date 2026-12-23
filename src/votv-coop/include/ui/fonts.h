// ui/fonts.h -- overlay font loading (render-thread UI layer).
//
// The stock ImGui default font, ProggyClean at 13 px, has NO Cyrillic glyphs. This module bakes a
// vendored family -- embedded in the DLL as RCDATA: Roboto, JetBrains Mono, Cascadia Code, Regular
// weight -- with Cyrillic glyph ranges, rasterized by imgui_freetype, which hints more sharply than
// stb_truetype at UI sizes.
//
// Fonts are baked at kPx * ui::scale::Ui(), the REAL rasterized size for the live resolution, never
// through io.FontGlobalScale, which stretches the bitmap and blurs it. Load() is re-entrant:
// ui::style::MaybeRescale clears the atlas and re-runs it when the scale or the family changes,
// then invalidates the DX11 device objects so the backend re-bakes. It must run between
// ImGui::CreateContext() and the first NewFrame, since the DX11 backend bakes the atlas lazily on
// frame 1.

#pragma once

#include <cstdint>

struct ImFont;

namespace ui::fonts {

// Base text sizes in px AT 1080p (the ui::scale reference). The baked size is
// this times ui::scale::Ui().
inline constexpr float kUiPx   = 16.f;

enum class Family : int { JetBrainsMono = 0, Roboto = 1, CascadiaCode = 2, Fixedsys = 3 };
inline constexpr int kFamilyCount = 4;

// The font roles, one baked face each. One is left: the menu and the panels. It is ImGui's default font, which every panel
// -- the developer menu, loading -- follows with no per-window push.
//
// Persisted as multivoid.ini ui.font.menu, one of fixedsys, roboto, jetbrains or cascadia, and switchable live in
// Settings > Multiplayer: Interface. The default is Fixedsys, the game's own terminal pixel font (FSEX300, font_terminal),
// taken from the VOTV assets and embedded as RCDATA like the rest.
enum class Role : int { Menu = 0 };
inline constexpr int kRoleCount = 1;

// (Re)bake the overlay fonts into the shared atlas at the current scale + the
// per-role families. Clears the atlas first. Call only BETWEEN frames (bring-up,
// or the MaybeRescale window before NewFrame).
void Load();

// The baked ImFont* for a role (nullptr only if the whole atlas failed -> the
// caller uses ImGui::GetFont()). PxFor = the px it was baked at (draw AddText at
// this size for the crisp 1:1 rasterization).
ImFont* FontFor(Role r);
float   PxFor(Role r);

const char* FamilyLabel(Family f);   // "JetBrains Mono", ...
const char* RoleLabel(Role r);       // the role's name in the player's language ("Menu / panels" in English)

// The registry token of a family -- what a pane passes to SetValue.
const char* FamilyToken(Family f);

// Follow the `ui.font` rows: once, at boot.
void SubscribeRows();

// Render thread, once per frame: when a row changed since the last frame (one atomic exchange),
// re-resolve them all and apply; the atlas rebuild is requested once when any family differed.
void ApplyRowsIfChanged();

// How many times a font row change was applied since boot; any thread. The settings drill's
// readiness.
uint32_t RowsApplies();

// The ImGui context that owned the atlas is being destroyed -- the failed bring-up retry path. Drop
// the cached ImFont* so the NEXT context re-loads instead of handing out a dangling pointer.
void OnContextDestroyed();

}  // namespace ui::fonts
