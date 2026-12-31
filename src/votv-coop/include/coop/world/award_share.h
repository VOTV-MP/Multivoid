// coop/world/award_share.h -- an achievement's or advancement's points reach the shared balance once per save.
//
// Completing one pays its award through lib_C::addPoints on the machine that completes it (ue_wrap/world/awards.h). A
// client's pay landed on its own mirror only, and was gone at the host's next balance row. A watch on lib_C::addPoints finds
// the award's frame up the caller chain, whose index names the entry:
//   * CLIENT: the pay is cancelled and claimed of the host (AwardClaim, the kind and the name).
//   * HOST: an award this save has paid is not paid again, its own or a claimed one; a new one is recorded and paid, a
//     claimed one with the award of the host's own game table.
// A claim waits for its sender's world to be ready and asks nothing of the player, who may be dead by the time it is
// served. A name with a character outside printable ASCII is left to the game, neither claimed nor recorded.

// A pay that joins the record while a guest is connected is told: the host says who earned it in its own feed and sends the
// facts to every world-ready client (AwardPaid), which words them with its own table's name. Not for a duplicate, a host alone
// or a claimer who has left. Join: nothing; the record is the host's, and a joiner gets no earlier line. Game thread.

#pragma once

#include "coop/session/disconnect_edge.h"
#include "ue_wrap/world/awards.h"

#include <cstdint>
#include <string>

namespace coop::net {
class Session;
struct AwardClaimPayload;
struct AwardPaidPayload;
}  // namespace coop::net

namespace coop::award_share {

void Install(coop::net::Session* session);

// HOST: the queued claims paid, at a bounded rate per sender; what waits for the record asked for once a second.
//
// The record of what was paid is the profile store's blob kPaidAwardsId, a line per award, so it keeps step with the world
// as the players' profiles do: what was paid when the world was gathered is written when it is saved, a host that quits
// without saving loses the points and the record of them together, a save under another name takes it along and a new save
// clears it. While the store cannot answer for it, the host's own award is paid by the game and a client's claim waits, and
// both join the list when it does; past the joiner's own bound (inventory_wait::OpenWait) it is held back for this world,
// the list is this session's alone and nothing is written over the file.
void Tick(coop::net::Session& session);

// HOST: a client's claim, its fields checked and queued.
void OnClaim(coop::net::Session& session, const coop::net::AwardClaimPayload& p, uint8_t senderSlot);

// CLIENT: the host's word that an award was paid: who earned it, said in this machine's language. Dropped with a log line when
// it is not valid, nobody holds its slot here or this game has no such entry.
void OnPaid(const coop::net::AwardPaidPayload& p);

// The counters and their summary line go; on SessionEnd the parsed record and what waits for it go too. A host whose last
// guest left keeps them.
void OnDisconnect(coop::subsystems::DisconnectEdge edge);

struct Counts {
    uint32_t paid = 0;        // HOST: awards paid into the balance (its own and clients')
    uint32_t duplicates = 0;  // HOST: an award already paid in this save, not paid again
    uint32_t refused = 0;     // HOST: a claim of no entry of the game's
    uint32_t claimed = 0;     // CLIENT: an award claimed of the host
    uint32_t shown = 0;       // lines of who earned one, said on this machine
};
Counts Read();

namespace dev {
// [dev] The drill's. Whether the record's FILE holds the award's line; `setBeside`, when given, is whether the set's record
// (set.txt) stands beside that file.
bool InFile(ue_wrap::awards::Kind kind, const std::wstring& name, bool* setBeside);
// [dev] The parsed record and the held blob are dropped, so the next pay or claim reads the file; false while something of
// the record has still to be written or to join it.
bool Drop();
// [dev] What waits for the record: the host's own pays, and the claims.
void Waiting(int* own, int* claims);
// [dev] The record has answered for this world, and whether the parsed list holds the award's line.
bool Answered();
bool Listed(ue_wrap::awards::Kind kind, const std::wstring& name);
// [dev] The last line of who earned one that this machine said: what it was made of, and whether the feed showed it (not held
// as hidden or silenced). Slot 0xFF while none was said.
struct Said {
    uint8_t slot = 0xFF;
    int32_t points = 0;
    std::string name;   // the table's row name
    bool shown = false;
};
Said LastSaid();
}  // namespace dev

}  // namespace coop::award_share
