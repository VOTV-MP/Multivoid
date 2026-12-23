// ui/palette.h -- the colours the ImGui surfaces draw with: one named constant per colour, by role.
//
// A header of constants and nothing else, so a pane includes it without joining any module's include
// cycle (ui/style.h is a member of one). A pane that needs a colour takes a token from here; it
// writes no ImVec4 or IM_COL32 literal of its own. The values are the ones the panes carried before
// this header existed, so no pixel moved.
//
// Where a row says what a colour means, it also says it in words (ui/status_label.h),
// so a colour here is never the only carrier of a state.

#pragma once

#include "imgui.h"

namespace ui::palette {

// ---- text, by meaning -------------------------------------------------------------------------------
inline constexpr ImVec4 kAccentText = ImVec4(0.55f, 0.82f, 1.00f, 1.00f);      // section headers, the gamemode
inline constexpr ImVec4 kErrorText = ImVec4(1.00f, 0.45f, 0.42f, 1.00f);       // a failure, a refusal, a destructive action's label
inline constexpr ImVec4 kErrorTextSoft = ImVec4(1.00f, 0.55f, 0.45f, 1.00f);   // a refused keybind, a locked rule's word
inline constexpr ImVec4 kWarnText = ImVec4(1.00f, 0.80f, 0.30f, 1.00f);        // waiting: an armed control, an id not proved yet
inline constexpr ImVec4 kWarnTextDim = ImVec4(1.00f, 0.82f, 0.35f, 0.85f);     // a peer running another build
inline constexpr ImVec4 kAlertText = ImVec4(1.00f, 0.60f, 0.20f, 1.00f);       // the rules in force differ from the saved ones
inline constexpr ImVec4 kOkText = ImVec4(0.50f, 0.90f, 0.50f, 1.00f);          // done: an event that fired
inline constexpr ImVec4 kOkTextSoft = ImVec4(0.55f, 0.85f, 0.55f, 1.00f);      // a rule that is on

// ---- button states ----------------------------------------------------------------------------------
inline constexpr ImVec4 kTransparent = ImVec4(0.00f, 0.00f, 0.00f, 0.00f);       // a button drawn as plain text (the help marker)

// ---- washes over a table row (a tenth of white or red) ----------------------------------------------
inline constexpr ImVec4 kWashLocked = ImVec4(1.00f, 0.00f, 0.00f, 0.10f);
inline constexpr ImVec4 kWashOff = ImVec4(1.00f, 1.00f, 1.00f, 0.10f);

// ---- a developer tool (shown only with the dev keys on): violet, a hue no player-facing state uses --------
inline constexpr ImVec4 kDevText = ImVec4(0.80f, 0.64f, 1.00f, 1.00f);
inline constexpr ImVec4 kDevBar = ImVec4(0.24f, 0.17f, 0.32f, 1.00f);
inline constexpr ImVec4 kDevBarHover = ImVec4(0.32f, 0.23f, 0.42f, 1.00f);
inline constexpr ImVec4 kDevBarActive = ImVec4(0.38f, 0.27f, 0.50f, 1.00f);

}  // namespace ui::palette
