// coop/world/event_cue_send.h -- the host's send of an event cue, for the lanes that own a cue's id.
//
// A lane says a world value at its change and tells a joiner whole, as MTA does (CStaticFunctionDefinitions.cpp:11128-11131,
// CMapManager.cpp:530-544). event_cue_sync takes the cues in and calls those lanes, so what they call is here, apart from it.

#pragma once

namespace coop::net { class Session; struct EventCuePayload; }

namespace coop::event_cue_send {

// The session cues are sent on, null at the teardown. Any thread.
void SetSession(coop::net::Session* session);

// HOST: a cue to one client or, with `slot` -1, to every connected one. False when this peer is not a running host, when
// nobody is connected, or when the send was refused.
bool SendTo(const coop::net::EventCuePayload& p, int slot);

}  // namespace coop::event_cue_send
