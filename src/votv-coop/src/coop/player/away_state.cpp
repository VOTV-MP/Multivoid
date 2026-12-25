// coop/player/away_state.cpp -- see coop/player/away_state.h.

#include "coop/player/away_state.h"

#include "coop/input/input_owner.h"
#include "ue_wrap/core/hot_path_guard.h"
#include "ue_wrap/engine/ui_menu.h"

#include <chrono>

namespace coop::away_state {
namespace {

Clock g_clock;         // game thread
bool  g_away = false;  // game thread

}  // namespace

bool Step(Clock& clock, bool inattentive, uint64_t nowMs) {
    if (!inattentive) {
        clock.running = false;
        return false;
    }
    if (!clock.running) {
        clock.running = true;
        clock.sinceMs = nowMs;
    }
    return nowMs - clock.sinceMs >= kAwayAfterMs;
}

uint64_t NowMs() {
    using namespace std::chrono;
    return static_cast<uint64_t>(duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count());
}

void Reset() {
    g_clock = {};
    g_away = false;
}

void Tick(uint64_t nowMs) {
    UE_ASSERT_GAME_THREAD("away_state::Tick");
    const bool menuUp = ue_wrap::ui_menu::PauseMenuUp();
    const bool inFront = coop::input::input_owner::ForegroundNow() == coop::input::input_owner::Front::Ours;
    g_away = Step(g_clock, menuUp || !inFront, nowMs);
}

bool Away() { return g_away; }

}  // namespace coop::away_state
