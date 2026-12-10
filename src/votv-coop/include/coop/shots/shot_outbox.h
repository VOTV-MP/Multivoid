// coop/shots/shot_outbox.h -- the client's send of its own shots: the ShotReport a gun's fire body ended with, and the
// ShotHits that follow it (the entries past the report's five, and a shot actor's hit that comes later). One queue for the
// whole client, in the order the messages go on the one ordered lane.
//   - A report waits for the player's own hand announce of the row's gun, so the host has the hand before the shot; a look
//     at the hand since the report that did not announce the gun means it never will, and the report is dropped, with the
//     hits queued behind it and the hits of its shot that come later. A hit of a shot whose report went is sent at once.
//   - A message the session took ends the swing of each prop entry (hit_target_prop::NoteSent); one that did not leave
//     ends it at once (NoteUnsent), so the prop reads as not authored and the next swing mints again.
//   - The blast ask of a launcher's shot (an ExplosionRequest the explosion lane makes at the rocket's or the bomb's blast)
//     rides the same queue: it waits behind the shot's report while that is queued, so the host has the shot first, and
//     leaves with it when the report is dropped; an ask made while the shot's own fire body still runs is held until the body
//     ends and its report is queued. A RETIRE (a sticky bomb that died without a blast) is ordered the same way. The
//     explosion lane counts what became of its asks through OutboxHooks; this module never includes it.
// Every drop is counted and said once. Game thread.

#pragma once

#include <cstddef>
#include <cstdint>

namespace coop::net {
class Session;
struct ShotReportPayload;
struct ShotHitEntry;
struct ExplosionRequestPayload;
}  // namespace coop::net

namespace coop::shots {
struct Row;
}  // namespace coop::shots

namespace coop::shots::outbox {

// Why a blast ask never left: its shot's report was dropped because the hand lane looked after the shot and did not
// announce the gun; the queue shed it or its shot's report (full, or the shot was dropped some other way); the session
// took no reliable message for it.
enum class AskDrop : uint8_t { NotAnnounced, Queued, NotSent };

// What the explosion lane hears of its asks: one was sent (its request kind), or one was dropped unsent and why.
struct OutboxHooks {
    void (*onSent)(uint8_t requestKind)                      = nullptr;
    void (*onDropped)(uint8_t requestKind, AskDrop reason)   = nullptr;
};

// Store the session; called every load tick.
void Install(coop::net::Session* s);

// Take the explosion lane's hooks; idempotent.
void SetHooks(const OutboxHooks& hooks);

// The blast ask of shot `p.shotId` (the report's number): it goes now when its report has gone, waits behind the report when
// that is still queued, and is dropped, counted through the hooks, when the report was dropped.
void QueueBlastAsk(const coop::net::ExplosionRequestPayload& p);

// A sticky bomb's death with no blast: the RETIRE of shot `seq`, ordered behind the shot's report like a blast ask. It is
// dropped silently when the report was dropped, since the host has no shot to retire.
void QueueRetire(uint16_t seq);

// A launcher's fire body of shot `seq` began, and ended with its report queued (or none to queue). A blast ask of the shot
// that is made between the two is held, and leaves behind the report when the body ends.
void BodyOpened(uint16_t seq);
void BodyClosed(uint16_t seq);

// The report of a shot of `row`: it goes now, or waits for the hand announce behind the messages queued before it.
void QueueReport(const Row& row, const coop::net::ShotReportPayload& p);

// `n` more entries of shot `seq`, in messages of at most six, behind whatever of that shot is queued.
void QueueHits(uint16_t seq, const coop::net::ShotHitEntry* hits, size_t n);

// A shot that will not be sent (a body that read no aim, so has no origin to report): the swing each of its `n` prop
// entries minted ends, and its number is marked, so a hit of it that comes later (a bolt's) is not sent either.
void Abandon(uint16_t seq, const coop::net::ShotHitEntry* hits, size_t n);

// Send what the hand announce lets go, drop what it can no longer. Every tick; cheap when the queue is empty.
void Tick();

// Whether nothing waits: no message queued and no blast ask or RETIRE held for a body still running. For a drill that says
// its last shot is sent only once the queue holds none of it.
bool Drained();

// A new world: what waits goes, ending the swings it held. The shot numbering belongs to the fire body.
void OnWorldChange();

// Say what the session sent and dropped, then forget it all.
void OnDisconnect();

}  // namespace coop::shots::outbox
