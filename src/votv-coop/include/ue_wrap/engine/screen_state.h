// ue_wrap/engine/screen_state.h -- what covers this machine's view: the black screens, the blood-loss blurs and the
// game-over screens on the viewport, and the view target. A census read now and then (after a revive), never per frame: it reads the
// object index, drained to the instant. The camera fade is not read: no Blueprint of the game starts or sets one
// (StartCameraFade, SetManualCameraFade appear in none), and its FadeAmount / bEnableFading are not reflected in this
// engine build.

#pragma once

#include <string>

namespace ue_wrap::engine {

struct ScreenState {
    int blackLive = 0;        // live blackScreen_C widgets, on the viewport or detached
    int blackOnScreen = 0;    // of those, the ones on the viewport
    int blackUnreadable = 0;  // of those, the ones whose IsInViewport could not be read
    int blurOnScreen = 0;     // ui_bloodLossBlur_C widgets on the viewport
    int blurUnreadable = 0;
    int gameOverOnScreen = 0; // ui_gameoverscreen_C widgets on the viewport (the game-over text sequence's screen)
    int gameOverLive = 0;     // live gameover_C sequences
    bool listed = false;      // the object index was seeded and drained to this instant
    std::wstring viewTarget;  // the local view target's class; empty when it could not be read
};

// Game thread; the object index, never a whole-array walk.
ScreenState ReadScreenState();

// The game-over text sequence (gameover_C: the Bad Sun's kill and the Evil's spawn it) types its message on its own
// screen (ui_gameoverscreen_C, a viewport layer above the HUD), then asks to travel to the menu.
// Every game-over screen off the viewport (RemoveFromParent) and every sequence ended (K2_DestroyActor). True once none
// is on the viewport, including when there is none; false while one cannot be read or the index cannot be brought to
// this instant. Game thread.
bool TakeDownGameOver();

}  // namespace ue_wrap::engine
