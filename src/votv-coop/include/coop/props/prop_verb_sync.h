// coop/props/prop_verb_sync.h -- a treasure chest's key, lid and gold, and a bee box's bees and honey, are the host's.
//
// A treasure chest (prop_treasureChest_C) takes its key when the key touches it, opens on action 4 once it has it, and
// gives 5000 points on action 7 while it holds its gold. A bee box (prop_beebox_C) takes bees from a held jar of them,
// fills with honey by its own random rolls each tick while it has bees, and gives a jar of honey when full. Each ran on
// the machine that did it, so every player's chest and hive stood apart, and a client's gold gave it no points. Now:
//   CLIENT -- its chest's open and gold go to the host (PropVerbAsk), the key's touch and the hive's rolls are refused
//             here; its hive's bees and honey run here (the jar leaves its hand, a honey jar comes to its inventory)
//             and are told to the host.
//   HOST   -- judges each ask (the prop, the sender within 4 m, three a second, the prop's own state) and opens its chest
//             or takes its gold (adding the points to the shared balance), or puts bees in or empties its hive; it names
//             each one's state (PropVerbState) when it changes and to a joiner, which a client writes and redraws.
// Game thread.

#pragma once

#include <cstdint>

namespace coop::net {
class Session;
struct PropVerbAskPayload;
struct PropVerbStatePayload;
struct EventCuePayload;
}  // namespace coop::net

namespace coop::prop_verb_sync {

void Install(coop::net::Session* session);
void Tick();

void OnAsk(int senderSlot, const coop::net::PropVerbAskPayload& p);  // HOST
void OnState(const coop::net::PropVerbStatePayload& p);              // CLIENT
// The car keys' alarm, as the host sounded it (EventCue 144): each copy sounds its own car. True when it was this cue.
inline constexpr uint32_t kCueCarAlarm = 144;
bool OnCue(const coop::net::EventCuePayload& p);

void OnDisconnect();

}  // namespace coop::prop_verb_sync
