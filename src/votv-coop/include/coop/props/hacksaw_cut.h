// coop/props/hacksaw_cut.h -- a client's hacksaw never completes a cut itself: the host makes it. And no saw of a shared
// world, the host's included, completes a cut of a thing that is gone.
//
// The saw (prop_hacksaw_C) runs only where it is held, and the tick that brings its `complete` to 1 spawns the scrap,
// calls the prop's `broken`, destroys it and ends the cut, in one call: on a client a container's spill would be that
// client's alone while the destroy took the host's copy. So on a client the script gate's PRE on the saw's ReceiveTick
// reads the sum the Blueprint will, and on the tick that would complete the cut of a keyed prop it cancels the body and
// asks the host (coop/props/container_break, op 1, sawn); every completing tick after it is cancelled too. The host makes
// the whole cut on its own prop (coop/props/saw_cut_host) and answers. DONE (op 3): the saw's own completeSaw ends the
// cut. REFUSED (op 2): the game's own hint "Cannot saw this prop!" and completeSaw, so nothing asks again. An unkeyed
// prop is not shared state and is cut locally. The latch is keyed on the prop's Key and the saw, and ends at completeSaw
// (a POST watch), the world's change and the session's end. Game thread.

#pragma once

#include <cstdint>
#include <string>

namespace coop::net {
class Session;
}  // namespace coop::net

namespace coop::props::hacksaw_cut {

// On a client session, or a host's with a guest in it, register the watches on the saw's ReceiveTick, completeSaw and
// playerHandUse_LMB (the script gate's name watches). Called every load tick; one attempt per watch, and a give-up
// retires every watch that did register, so the saw runs wholly native.
void Install(coop::net::Session* session);

// CLIENT: the host made the cut of the prop keyed `propKey` (container_break, op 3), or refused it (op 2).
void OnDone(const std::wstring& propKey);
void OnRefused(const std::wstring& propKey);

// The saws whose target was gone that the PRE cancelled, once for each saw and cut (the drills read it).
uint32_t GoneTargetCancels();

// What the PRE on the saw's ReceiveTick has seen on this client since the session began: calls, and those it cancelled.
uint32_t TickCalls();
uint32_t TickCancels();

// Puts back a copy the saw's start set simulating when its POST was skipped, and forgets the cut when the world changes.
// Game thread.
void Tick();

// The session ended: the counts are said and the cut is forgotten.
void OnDisconnect();

}  // namespace coop::props::hacksaw_cut
