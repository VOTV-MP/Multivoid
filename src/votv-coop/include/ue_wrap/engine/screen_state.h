// ue_wrap/engine/screen_state.h -- what covers this machine's view: the black screens, the game-over sequences and the
// blood-loss blurs on the viewport, and the view target. A census read now and then (after a revive), never per frame: it reads the
// object index, drained to the instant. The camera fade is not read: the game's Blueprints start and set none
// (StartCameraFade, SetManualCameraFade appear in none), the mod starts one after a revive (camera_fade.h), and its
// FadeAmount / bEnableFading are not reflected in this engine build.

#pragma once

#include <string>

namespace ue_wrap::engine {

struct ScreenState {
    int blackLive = 0;        // live blackScreen_C widgets, on the viewport or detached
    int blackOnScreen = 0;    // of those, the ones on the viewport
    int blackUnreadable = 0;  // of those, the ones whose IsInViewport could not be read
    int gameOverLive = 0;        // live game-over sequences, the actors
    int gameOverOnScreen = 0;    // their screens on the viewport
    int gameOverUnreadable = 0;  // their screens whose IsInViewport could not be read
    int blurOnScreen = 0;     // ui_bloodLossBlur_C widgets on the viewport
    int blurUnreadable = 0;
    bool listed = false;      // the object index was seeded and drained to this instant
    std::wstring viewTarget;  // the local view target's class; empty when it could not be read
};

// Game thread; the object index, never a whole-array walk.
ScreenState ReadScreenState();

// Ends every game-over sequence that stands and takes its screen off the viewport. With the actor go its tone and its
// pending delays, the last of which would travel to the menu. True once none stands and no screen of it is on the
// viewport, none having been there included; false when that could not be read. Game thread; the object index.
bool TakeDownGameOver();

}  // namespace ue_wrap::engine
