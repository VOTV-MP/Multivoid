// ui/fonts.h -- overlay font loading (render-thread UI layer).
//
// The stock ImGui default font, ProggyClean at 13 px, has NO Cyrillic glyphs. This module bakes a
// vendored family -- embedded in the DLL as RCDATA: Roboto, JetBrains Mono, Cascadia Code, Regular
// weight -- with Cyrillic glyph ranges, rasterized by imgui_freetype, which hints more sharply than
// stb_truetype at UI sizes.
//
// Fonts are baked at kPx * ui::scale::Ui(), the REAL rasterized size for the live resolution, never
// through io.FontGlobalScale, which stretches the bitmap and blurs it. Load() is re-entrant:
// ui::style::MaybeRescale clears the atlas and re-runs it when the scale changes,
// then invalidates the DX11 device objects so the backend re-bakes. It must run between
// ImGui::CreateContext() and the first NewFrame, since the DX11 backend bakes the atlas lazily on
// frame 1.

#pragma once

struct ImFont;

namespace ui::fonts {

// Base text sizes in px AT 1080p (the ui::scale reference). The baked size is
// this times ui::scale::Ui().
inline constexpr float kUiPx   = 16.f;

// The font roles, one baked face each. One is left: the menu and the panels. It is ImGui's default font, which every panel
// (the developer menu's) follows with no per-window push. Its family is Fixedsys, the game's own terminal pixel
// font (FSEX300, font_terminal), taken from the VOTV assets and embedded as RCDATA like the rest.
enum class Role : int { Menu = 0 };
inline constexpr int kRoleCount = 1;

// (Re)bake the overlay fonts into the shared atlas at the current scale. Clears the atlas first. Call only BETWEEN frames
// (bring-up, or the MaybeRescale window before NewFrame).
void Load();

// The baked ImFont* for a role (nullptr only if the whole atlas failed -> the
// caller uses ImGui::GetFont()). PxFor = the px it was baked at (draw AddText at
// this size for the crisp 1:1 rasterization).
ImFont* FontFor(Role r);
float   PxFor(Role r);

// The ImGui context that owned the atlas is being destroyed -- the failed bring-up retry path. Drop
// the cached ImFont* so the NEXT context re-loads instead of handing out a dangling pointer.
void OnContextDestroyed();

}  // namespace ui::fonts
