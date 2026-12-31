// coop/items/broom_push.h -- HOST: what a broom stroke, or the base trasher, sets moving moves the
// same on every peer.
//
// The stroke's last loop sets a velocity on the root body of every physics actor in its sphere. A
// pushed prop is in nobody's hand, so no held-prop stream carries it. The push is caught at the
// native seam on the velocity setter and each pushed prop coasts on the driven-prop channel
// (coop/props/prop_drive_host) until it rests; a prop a verb holds stays that verb's. A pushed clump
// is trash and goes to the trash lane (coop/props/trash_roll). The base trasher throws one prop a
// second through the same setter: it coasts too, under the coast cap the broom does not ask; the
// clump the trasher spawns and throws in that run is a birth and is not taken here.
//
// The trash a stroke knocks out of a dispenser pile coasts from the finish of its deferred spawn, at
// a seam armed only while a `broomed` body runs. Game thread; the velocity seam is installed on every
// peer, the spawn seam on a host, and both act on the host alone.

#pragma once

namespace coop::net { class Session; }

namespace coop::broom_push {

// Install the seam once and re-cache the session; a seam that cannot install is said once and not
// retried. Game thread.
void Install(coop::net::Session* session);

// Host: dispenser pile `pile`'s `broomed` body begins, and ends -- the window in which a spawn that
// pile's bytecode finishes is trash the stroke knocked out of it. Game thread.
void OnDispenseBegin(void* pile);
void OnDispenseEnd();

// Host, per gameplay tick after the host spawn watcher's drain: hand what the strokes since the last
// tick pushed (the trasher's too) and dispensed to the lane that streams it. The order is the point: a prop a stroke
// dispensed has no element id until the drain names it, so a stream opened before the drain is
// refused. Game thread.
void Tick();

// Session end: forget pushes not yet handed on and report the tally. Game thread.
void OnDisconnect();

// [dev] HOST, for the zero gravity drill: the base trasher's push has opened or re-timed a row on `prop` this
// session. Game thread.
bool TrasherCoasted(void* prop);

}  // namespace coop::broom_push
