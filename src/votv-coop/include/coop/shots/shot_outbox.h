// coop/shots/shot_outbox.h -- the client's send of its own shots: the ShotReport a gun's fire body ended with, and the
// ShotHits that follow it (the entries past the report's five, and a shot actor's hit that comes later). One queue for the
// whole client, in the order the messages go on the one ordered lane.
//   - A report waits for the player's own hand announce of the row's gun, so the host has the hand before the shot; a look
//     at the hand since the report that did not announce the gun means it never will, and the report is dropped, with the
//     hits queued behind it and the hits of its shot that come later. A hit of a shot whose report went is sent at once.
//   - A message the session took ends the swing of each prop entry (hit_target_prop::NoteSent); one that did not leave
//     ends it at once (NoteUnsent), so the prop reads as not authored and the next swing mints again.
// Every drop is counted and said once. Game thread.

#pragma once

#include <cstddef>
#include <cstdint>

namespace coop::net {
class Session;
struct ShotReportPayload;
struct ShotHitEntry;
}  // namespace coop::net

namespace coop::shots {
struct Row;
}  // namespace coop::shots

namespace coop::shots::outbox {

// Store the session; called every load tick.
void Install(coop::net::Session* s);

// The report of a shot of `row`: it goes now, or waits for the hand announce behind the messages queued before it.
void QueueReport(const Row& row, const coop::net::ShotReportPayload& p);

// `n` more entries of shot `seq`, in messages of at most six, behind whatever of that shot is queued.
void QueueHits(uint16_t seq, const coop::net::ShotHitEntry* hits, size_t n);

// A shot that will not be sent (a body that read no aim, so has no origin to report): the swing each of its `n` prop
// entries minted ends, and its number is marked, so a hit of it that comes later (a bolt's) is not sent either.
void Abandon(uint16_t seq, const coop::net::ShotHitEntry* hits, size_t n);

// Send what the hand announce lets go, drop what it can no longer. Every tick; cheap when the queue is empty.
void Tick();

// A new world: what waits goes, ending the swings it held. The shot numbering belongs to the fire body.
void OnWorldChange();

// Say what the session sent and dropped, then forget it all.
void OnDisconnect();

}  // namespace coop::shots::outbox
