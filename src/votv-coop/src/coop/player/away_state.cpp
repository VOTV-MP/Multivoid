// coop/player/away_state.cpp -- see coop/player/away_state.h.

#include "coop/player/away_state.h"

#include "ue_wrap/core/hot_path_guard.h"
#include "ue_wrap/engine/ui_menu.h"

#include <chrono>

namespace coop::away_state {
namespace {

namespace IO = coop::input::input_owner;

Clock g_clock;         // game thread
bool  g_away = false;  // game thread

// The away drill's seams, game thread.
std::optional<IO::Front> g_devFront;
bool g_devIgnoreMenu = false;
void (*g_devAfterTick)(uint64_t) = nullptr;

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
    const bool menuUp = !g_devIgnoreMenu && ue_wrap::ui_menu::PauseMenuUp();
    const bool inFront = (g_devFront ? *g_devFront : IO::ForegroundNow()) == IO::Front::Ours;
    g_away = Step(g_clock, menuUp || !inFront, nowMs);
    if (g_devAfterTick) g_devAfterTick(nowMs);
}

bool Away() { return g_away; }

void DevFront(std::optional<IO::Front> front) { g_devFront = front; }
void DevIgnoreMenu(bool on) { g_devIgnoreMenu = on; }
void DevAfterTick(void (*fn)(uint64_t nowMs)) { g_devAfterTick = fn; }

}  // namespace coop::away_state
