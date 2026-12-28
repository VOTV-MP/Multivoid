// coop/world/award_share.h -- an achievement's or advancement's points reach the shared balance once per save.
//
// Completing one pays its award through lib_C::addPoints on the machine that completes it (ue_wrap/world/awards.h). A
// client's pay landed on its own mirror only, and was gone at the host's next balance row. A watch on lib_C::addPoints finds
// the award's frame up the caller chain, whose index names the entry:
//   * CLIENT: the pay is cancelled and claimed of the host (AwardClaim, the kind and the name).
//   * HOST: an award this save has paid is not paid again, its own or a claimed one; a new one is recorded and paid, a
//     claimed one with the award of the host's own game table.
// A claim is believed as an honest client's: a modified one can claim each award once. It waits for its sender's world to
// be ready and asks nothing of the player, who may be dead by the time it is served.

// The record is awards.txt beside the save's player profiles, a line per award, and it keeps step with the world as they do
// (coop/player/player_profile_store): what was paid when the world was gathered is written when the world is saved, so a
// host that quits without saving loses the points and the record of them together. It goes where the profiles go when a
// save takes another name, and a new save clears it with them. Join: nothing; the record is the host's. Game thread.

#pragma once

#include <cstdint>
#include <string>

namespace coop::net {
class Session;
struct AwardClaimPayload;
}  // namespace coop::net

namespace coop::award_share {

void Install(coop::net::Session* session);

// HOST: the queued claims paid, at a bounded rate per sender.
void Tick(coop::net::Session& session);

// HOST: a client's claim, its fields checked and queued.
void OnClaim(coop::net::Session& session, const coop::net::AwardClaimPayload& p, uint8_t senderSlot);

// HOST: the game gathered the world into its save object; the world was saved as `slot`, its profiles cut there already.
void OnWorldGathered();
void OnWorldSaved(const std::wstring& slot);

// HOST: an award paid since the last gather.
bool AnythingPending();

void OnDisconnect();

struct Counts {
    uint32_t paid = 0;        // HOST: awards paid into the balance (its own and clients')
    uint32_t duplicates = 0;  // HOST: an award already paid in this save, not paid again
    uint32_t refused = 0;     // HOST: a claim of no entry of the game's
    uint32_t claimed = 0;     // CLIENT: an award claimed of the host
};
Counts Read();

namespace dev {
// [dev] The drill's: the record's file, and the record in memory dropped and read from it, as a load of the save does.
std::wstring RecordFile();
void Reread();
}  // namespace dev

}  // namespace coop::award_share
