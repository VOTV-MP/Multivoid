// ui/palette.h -- the colours the F1 menu's panes draw with: one named constant per colour, by role.
//
// A header of constants and nothing else, so a pane includes it without joining any module's include
// cycle (ui/style.h is a member of one). A pane that needs a colour takes a token from here; it
// writes no ImVec4 or IM_COL32 literal of its own. The values are the ones the panes carried before
// this header existed, so no pixel moved; the single merge is kErrorText, which also stands where
// the Events pane's dangerous-event text used (1.0, 0.45, 0.40), a blue channel 0.02 apart.
//
// Where a row in the F1 menu says what a colour means, it also says it in words (ui/status_label.h),
// so a colour here is never the only carrier of a state.

#pragma once

#include "imgui.h"

namespace ui::palette {

// ---- text, by meaning -------------------------------------------------------------------------------
inline constexpr ImVec4 kAccentText = ImVec4(0.55f, 0.82f, 1.00f, 1.00f);      // section headers, the gamemode, the nav bars' label
inline constexpr ImVec4 kErrorText = ImVec4(1.00f, 0.45f, 0.42f, 1.00f);       // a failure, a refusal, a destructive action's label
inline constexpr ImVec4 kErrorTextSoft = ImVec4(1.00f, 0.55f, 0.45f, 1.00f);   // a refused keybind, a locked rule's word
inline constexpr ImVec4 kCautionText = ImVec4(1.00f, 0.85f, 0.45f, 1.00f);     // an event that is risky but not dangerous
inline constexpr ImVec4 kWarnText = ImVec4(1.00f, 0.80f, 0.30f, 1.00f);        // waiting: an armed control, an id not proved yet
inline constexpr ImVec4 kWarnTextDim = ImVec4(1.00f, 0.82f, 0.35f, 0.85f);     // a peer running another build
inline constexpr ImVec4 kAlertText = ImVec4(1.00f, 0.60f, 0.20f, 1.00f);       // the rules in force differ from the saved ones
inline constexpr ImVec4 kOkText = ImVec4(0.50f, 0.90f, 0.50f, 1.00f);          // done: an event that fired
inline constexpr ImVec4 kOkTextSoft = ImVec4(0.55f, 0.85f, 0.55f, 1.00f);      // a rule that is on
inline constexpr ImVec4 kOkTextBright = ImVec4(0.55f, 1.00f, 0.60f, 1.00f);    // the skin in use
inline constexpr ImVec4 kTimeText = ImVec4(0.55f, 0.85f, 0.95f, 1.00f);        // when the game schedules an event

// ---- button states ----------------------------------------------------------------------------------
inline constexpr ImVec4 kTransparent = ImVec4(0.00f, 0.00f, 0.00f, 0.00f);       // a button drawn as plain text (the help marker)
inline constexpr ImVec4 kButtonCapture = ImVec4(0.65f, 0.45f, 0.12f, 1.00f);       // a keybind button waiting for its key
inline constexpr ImVec4 kButtonCaptureHover = ImVec4(0.75f, 0.55f, 0.18f, 1.00f);
inline constexpr ImVec4 kButtonBound = ImVec4(0.22f, 0.42f, 0.28f, 1.00f);         // a keybind button that holds a key
inline constexpr ImVec4 kButtonBoundHover = ImVec4(0.28f, 0.52f, 0.36f, 1.00f);
inline constexpr ImVec4 kButtonCurrent = ImVec4(0.16f, 0.42f, 0.20f, 1.00f);       // the skin tile in use
inline constexpr ImVec4 kButtonCurrentHover = ImVec4(0.20f, 0.50f, 0.24f, 1.00f);
inline constexpr ImVec4 kButtonCurrentActive = ImVec4(0.24f, 0.58f, 0.28f, 1.00f);

// ---- washes over a table row (a tenth of white or red) ----------------------------------------------
inline constexpr ImVec4 kWashLocked = ImVec4(1.00f, 0.00f, 0.00f, 0.10f);
inline constexpr ImVec4 kWashOff = ImVec4(1.00f, 1.00f, 1.00f, 0.10f);

// ---- the framed category bars of the nav tree (the label is kAccentText) ----------------------------
inline constexpr ImVec4 kNavBar = ImVec4(0.18f, 0.20f, 0.25f, 1.00f);
inline constexpr ImVec4 kNavBarHover = ImVec4(0.26f, 0.30f, 0.38f, 1.00f);
inline constexpr ImVec4 kNavBarActive = ImVec4(0.30f, 0.35f, 0.45f, 1.00f);

// ---- the control a search result lands on (its alpha is the flash's fade) ---------------------------
inline constexpr ImVec4 kAnchorFlash = ImVec4(1.00f, 0.85f, 0.30f, 1.00f);

// ---- a developer tool (shown only with the dev keys on): violet, a hue no player-facing state uses --------
inline constexpr ImVec4 kDevText = ImVec4(0.80f, 0.64f, 1.00f, 1.00f);
inline constexpr ImVec4 kDevBar = ImVec4(0.24f, 0.17f, 0.32f, 1.00f);
inline constexpr ImVec4 kDevBarHover = ImVec4(0.32f, 0.23f, 0.42f, 1.00f);
inline constexpr ImVec4 kDevBarActive = ImVec4(0.38f, 0.27f, 0.50f, 1.00f);

// ---- the network-stats overlay (draw-list colours, packed) ------------------------------------------
inline constexpr ImU32 kStatsRx = IM_COL32(110, 205, 255, 255);        // receive: the roster's sky blue
inline constexpr ImU32 kStatsTx = IM_COL32(255, 179, 64, 255);         // send: the host's amber
inline constexpr ImU32 kStatsDim = IM_COL32(160, 165, 175, 255);
inline constexpr ImU32 kStatsBright = IM_COL32(236, 238, 242, 255);
inline constexpr ImU32 kStatsGraphBg = IM_COL32(255, 255, 255, 10);
inline constexpr ImU32 kStatsBorder = IM_COL32(255, 255, 255, 18);
inline constexpr ImU32 kStatsLinked = IM_COL32(120, 230, 130, 255);    // the status dot with a session
inline constexpr ImU32 kStatsUnlinked = IM_COL32(120, 125, 135, 255);  // the status dot without one

}  // namespace ui::palette
