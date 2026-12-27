// coop/props/self_end.h -- a prop that ends by its own act ends on the host.
//
// A flare grenade, a comet and a lithium piece end with a blast when they are thrown or wetted, a landmine when its
// last stander steps off, and a disguised prop (the impostor) when nobody sees it. A guest's copy of a prop the host
// owns never runs that ending. The host's copy ends by itself where it can feel the cause; where only the thrower's
// copy feels it, the guest says so (PropSelfEnd) and the host runs the game's own body on its prop. An impostor the
// host does not see is asked about: it stays while any guest sees it. A host alone runs every ending as in single
// player. Nothing for a joiner: what has ended is not in the snapshot, and a copy not bound yet runs no ending.
// Game thread.

#pragma once

#include <cstdint>

namespace coop::net {
class Session;
struct PropSelfEndPayload;
}  // namespace coop::net

namespace coop::self_end {

// Cache the session and take the watches (once per process). Called each time the install fanout runs.
void Install(coop::net::Session* session);

// CLIENT: tell the host of the contacts waiting for their copy's element id. One compare while none waits.
void Tick();

// HOST: a client's word from peer slot `slot` (contact, seen, unseen). Validated at the router. Game thread.
void OnHostMessage(coop::net::Session& session, const coop::net::PropSelfEndPayload& p, int slot);

// CLIENT: the host's question (look): answered from this player's own screen. Validated at the router.
void OnClientMessage(const coop::net::PropSelfEndPayload& p);

// Peer slot `slot` left: it counts as not seeing every impostor it was asked about.
void OnSlotLeft(uint8_t slot);

// Session end, or the last peer left: the waiting contacts, the open questions and the counts go.
void OnDisconnect();

// Why a message was refused. Counted by reason and said once each; never shown to a player.
enum class Refusal : uint8_t { Malformed, WrongWay, NotReady, Budget, Gone, NotAuthor, Unasked, Count };
void NoteRefused(Refusal why, int slot);

// This session's counts, for a drill.
struct Counts {
    uint32_t cancelled = 0;    // CLIENT: copies whose ending was cancelled, one an actor
    uint32_t told = 0;         // CLIENT: contacts told to the host
    uint32_t toldLate = 0;     // CLIENT: of them, told after waiting for the element id
    uint32_t evicted = 0;      // CLIENT: waiting contacts dropped for a newer one
    uint32_t tellSkipped = 0;  // CLIENT: contacts the dev red kept untold, one a waiting contact
    uint32_t answeredSeen = 0, answeredUnseen = 0;  // CLIENT: the answers to the host's question
    uint32_t ran = 0;          // HOST: a guest's contact whose body ran
    uint32_t notRun = 0;       // HOST: a guest's contact the dev red dropped unrun
    uint32_t asked = 0;        // HOST: impostor questions opened
    uint32_t seen = 0, unseen = 0;                   // HOST: the answers taken
    uint32_t removed = 0;      // HOST: impostors ended because every asked guest saw none
    uint32_t refused[static_cast<int>(Refusal::Count)] = {};
};
Counts CountsNow();

namespace dev {   // called only from src/coop/dev/ (the self-ending drill); compiled always, inert at None
// One half of the lane broken for a drill's red arm.
enum class Red : uint8_t {
    None,
    LocalEnd,         // CLIENT: the guest's copy ends by itself
    NoTell,           // CLIENT: a cancelled contact is never told
    NoRun,            // HOST: a guest's word runs nothing
    NoAsk,            // HOST: the impostor's tick runs as it is
    WhoOff,           // HOST: a word is not checked against its sender
};
void SetRed(Red red);
}  // namespace dev

}  // namespace coop::self_end
