// coop/dev/turn_on_drill_fit.h -- the turn-on drill's last check: does the Host this game window's status box hold the longest
// texts the window can say, in English and in Russian? It opens the window again in each language, puts each text on its status
// line the way an outcome of hosting arrives, reads the laid-out text, its frame and the window, and takes one picture per
// language with the longest text standing.

#pragma once

#include <string>

namespace coop::dev::turn_on_drill_fit {

enum class Step { Wait, Held, Fail, Invalid };

// One step per frame tail, from the first one after the Host window is open with online services on. `what` says why on Fail and
// Invalid. It writes ui.language; the caller puts its line back. Game thread.
Step Tick(std::string& what);

}  // namespace coop::dev::turn_on_drill_fit
