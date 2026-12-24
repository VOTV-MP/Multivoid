// harness/pump.h -- the frame's callback: the mod's session tick, on the game thread once a frame of the
// game and at most sixty times a second, in the phase the timeline thread set; in the play phase the frames
// between two ticks move what is shown (coop/session/frame_step); and the watchdogs that deliberately do
// not ride inside it. The join's two waits hold the menu's phase.

#pragma once

namespace coop::net { class Session; }

namespace harness::pump {

// What a frame runs: Off the posted tasks only; Menu the session tick and the frame tail; Play the play
// loop's body.
enum class Phase : int { Off, Menu, Play };

// The play loop's body of a frame (harness/play_tick). Game thread.
using PlayBody = void (*)(coop::net::Session& session);

// The session every frame drives and the play loop's body, handed over once at process boot, and the
// frame callback registered with the dispatcher. Nothing runs before it.
void Start(coop::net::Session* session, PlayBody play);

// The phase from here on. Returns after a callback now running has ended, so nothing of the old phase
// runs later. Timeline thread; asked on the game thread (PhaseScope too), the phase is stored without the
// wait and the call is logged as an error.
void SetPhase(Phase phase);

// SetPhase for a stretch of the timeline thread, putting back at its end the phase it found, with the
// same wait. It holds nothing between, so scopes nest. Timeline thread.
class PhaseScope {
  public:
    explicit PhaseScope(Phase phase);
    ~PhaseScope();
    PhaseScope(const PhaseScope&) = delete;
    PhaseScope& operator=(const PhaseScope&) = delete;

  private:
    Phase found_;
};

// The tail every frame of the session tick runs, in a session or out of one, at the menu or in a world:
// the nameplates, the dev overlays, the chat feed, the lookup parity probes, the game window's subclass,
// the input owner's tick and the shutdown hooks. One list, so an item added for one phase runs on the
// other's frames too. Game thread.
void TickFrameTail();

// The watchdogs that cover a failure of the frame itself, and therefore the one thing that must not ride
// in it: a stalled game thread stops the watchdog and the tick it is supposed to be watching together.
// Called from the timeline thread instead -- safe there, since it touches atomics and posts its flee.
void TickWatchdogs();

}  // namespace harness::pump
