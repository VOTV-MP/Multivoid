// ue_wrap/engine/camera_fade.h -- the engine's own camera fade on the local view: the picture comes up out of black.
// The engine counts the time and ends the fade itself, so nothing here ticks or holds state.

#pragma once

namespace ue_wrap::engine {

// Show black now and fade it away over `seconds` on the local PlayerCameraManager. The black is set first, since
// the timed fade alone would leave the old amount until the next camera update and show one clear frame. Nothing is
// called unless both calls resolve and their parameters fit, because the set black alone would stay for good. False,
// with one log line, when it did not start. Game thread.
bool FadeInFromBlack(float seconds);

}  // namespace ue_wrap::engine
