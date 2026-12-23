// ui/native_screen_footer.h -- the one footer of our native windows (docs/votv-ui-style.md, Footer). A band 64 high whose
// buttons are 44 high: Back at the bottom left, a secondary action after it if the window has one, and the primary action at
// the bottom right, at least 200 wide with its label at 16. Back and a secondary are at least 150 wide with the label at 12,
// a longer label widening its button, and 8 px lies between neighbours. Between the secondary and the primary sits the status slot, which takes the rest of the row. The server
// browser's footer and every window of `ui/browser_input_screens` are built from these four calls, in that order, into a
// HorizontalBox. Game thread only.

#pragma once

#include <cstdint>
#include <optional>

namespace ui::native_screen {

inline constexpr float kFooterBandH = 64.f;
inline constexpr float kFooterBtnH = 44.f;
inline constexpr float kFooterSideW = 150.f;
inline constexpr float kFooterPrimaryW = 200.f;
inline constexpr float kFooterGapPx = 8.f;
inline constexpr int32_t kFooterPrimaryPx = 16;

// Back, at the left of `footer`. Returns the button, or null when a widget did not spawn (logged). `donorBtn` is the game
// button whose look every button of ours clones.
void* BuildFooterBack(void* footer, void* donorBtn, const wchar_t* label);

// A secondary action, after Back.
void* BuildFooterSecondary(void* footer, void* donorBtn, const wchar_t* label);

// The status slot: a VerticalBox that takes the rest of the row between the secondary and the primary, its lines centred
// vertically and clipped at its edge, so a status line never reaches a button. A window with no status in its footer builds it
// anyway and leaves it empty: it is the slack that puts the primary at the right edge. Returns the box, or null (logged).
void* BuildFooterStatus(void* footer);

// The primary action, at the right edge; it needs the status slot built before it.
void* BuildFooterPrimary(void* footer, void* donorBtn, const wchar_t* label);

// Enables or disables a footer button. The button has ONE label, and its colour is written here from the state: the label
// colour of an enabled button, the dim colour of a disabled one. The engine's own disabled look is never relied on to
// recolour it. False when the engine call was refused (nothing changed, ask again).
bool SetFooterButtonEnabled(void* button, bool enabled);

// Shows or hides a footer button with the room it takes: the sized box that holds its width and the gap after it goes with it,
// so a hidden button leaves no hole in the row. False when the box could not be found or the engine call was refused.
bool SetFooterButtonShown(void* button, bool shown);

// Whether that sized box is shown now, for a drill; nullopt when it cannot be read.
std::optional<bool> FooterButtonShown(void* button);

}  // namespace ui::native_screen
