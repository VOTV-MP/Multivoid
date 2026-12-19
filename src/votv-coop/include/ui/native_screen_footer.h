// ui/native_screen_footer.h -- the one footer of our native windows (docs/votv-ui-style.md, Footer). A band 64 high whose
// buttons are 44 high: Back at the bottom left, a secondary action after it if the window has one, and the primary action at
// the bottom right, 200 wide with its label at 16. Back and a secondary are 150 wide with the label at 12, and 8 px lies
// between neighbours. The server browser's footer and every window of `ui/browser_input_screens` are built from these three
// calls, in that order, into a HorizontalBox; the host windows keep their own until they are moved onto it. Game thread only.

#pragma once

#include <cstdint>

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

// The primary action: a spacer that takes the rest of the row, then the button at the right edge.
void* BuildFooterPrimary(void* footer, void* donorBtn, const wchar_t* label);

// Enables or disables a footer button. The button has ONE label, and its colour is written here from the state: the label
// colour of an enabled button, the dim colour of a disabled one. The engine's own disabled look is never relied on to
// recolour it. False when the engine call was refused (nothing changed, ask again).
bool SetFooterButtonEnabled(void* button, bool enabled);

}  // namespace ui::native_screen
