// coop/interactables/virus_screens.h -- a virus signal's screens on every player's desk.
//
// Saving the signal named "virus" runs the desk's virusEvent on the host alone. What that does to the world is the
// host's and crosses by the lanes of those things; its picture and sounds are the desk widget's own
// (ui_consolesAtlas_C: beginVirus shows the death screens one by one and turns the lights red, stopVirus takes them
// down), with the powerDown sound the blackout's trigger plays for the machine it runs on. HOST: the widget's two
// functions, watched at the script gate, go out as an EventCue, and the begin to a joiner while the screens stand.
// CLIENT: its own desk's widget gets the same two calls, and an end that follows a begin shown here plays the
// powerDown sound; an end that comes while screens are still to be shown waits for the last one. A session that ends
// while they are shown takes them down, and its world goes with it. Game thread.

#pragma once

#include "coop/session/disconnect_edge.h"

#include <cstdint>

namespace coop::net {
class Session;
struct EventCuePayload;
}  // namespace coop::net

namespace coop::virus_screens {

// The EventCue id; the cue registry's ids are append-only. x = 1 the event began, 0 it ended.
inline constexpr uint32_t kCueVirusScreens = 218;

// Keeps the session, listens for a new world and watches the widget's two functions. Called each time the install
// fanout runs.
void Install(coop::net::Session* session);

// HOST: the begin to a joiner at its world-ready (coop/session/connect_replay), while the screens stand.
void SendJoin(int slot);

// A client's receiver: true when the cue was this lane's.
bool OnCue(const coop::net::EventCuePayload& p);

// The session ended: screens shown here come down. The last guest's leaving changes nothing on a host.
void OnDisconnect(coop::subsystems::DisconnectEdge edge);

// [dev] For the drill: the begins and ends this peer has handled in this process (a host's own watches, a client's
// cues, whether or not the widget took them), when the latest begin was (coop::net::NowMs), the powerDown sounds this
// lane played, the ends that came with screens still to be shown, and whether an end waits here now.
struct Seen {
    uint32_t begins = 0;
    uint32_t ends = 0;
    uint64_t beganMs = 0;
    uint32_t sounds = 0;
    uint32_t early = 0;
    bool owed = false;
};
Seen SeenCounts();

// [dev] For the drill, on the host: the next begin goes to no client; and the begin to one slot as a joiner gets it,
// whatever virus_red says.
void DevHoldNextBegin();
void DevSendBegin(int slot);

}  // namespace coop::virus_screens
