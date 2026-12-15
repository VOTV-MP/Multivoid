// coop/world/award_share.h -- an achievement's or advancement's points reach the shared balance once per save.
//
// Completing one pays its award through lib_C::addPoints on the machine that completes it (ue_wrap/world/awards.h). A
// client's pay landed on its own mirror only, and was gone at the host's next balance row. Now each award is paid ONCE
// per save, whoever completes it first: a watch on lib_C::addPoints finds the award's frame up the caller chain (the
// entry's index there names it). On the HOST an award already paid in this save is cancelled, a new one is recorded
// and runs. On a CLIENT the pay is cancelled and claimed (AwardClaim, the kind and the name); the host pays its OWN
// table's award for that name unless the save has paid it, or its own save completed that advancement. The record is a
// host-side file in the save slot's folder, <mod data>/coop_players/<slot>/awards.txt (player_profile_store::SlotDir), a
// line per award, so a rejoin or a reload pays nothing twice; it does not travel with the .sav. It is read again at a pay
// or a claim once the host hosts another world (the profile store's new-world announce, or a new slot serial). A client's claim
// is believed as an honest client's (a modified one can claim each award once). The host's judge runs per claimer from
// a bounded queue (its world ready, its player alive); a refusal is counted and said through the lane's tally. Join:
// nothing at the cut; the record stays on the host, in the slot's folder. Game thread.

#pragma once

#include <cstdint>
#include <string>

namespace coop::net {
class Session;
struct AwardClaimPayload;
}  // namespace coop::net

namespace coop::award_share {

void Install(coop::net::Session* session);

// Per frame: the watch settled, the record loaded when the host's slot changes, and on the host the queued claims paid.
void Tick(coop::net::Session& session);

// HOST: a client's claim, its fields checked and queued.
void OnClaim(coop::net::Session& session, const coop::net::AwardClaimPayload& p, uint8_t senderSlot);

void OnDisconnect();

struct Counts {
    uint32_t paid = 0;        // HOST: awards paid into the balance (its own and clients')
    uint32_t duplicates = 0;  // HOST: an award already paid in this save, not paid again
    uint32_t claimed = 0;     // CLIENT: an award claimed of the host
};
Counts Read();

// HOST: a save named `slot` was just created. Its name was free on disk, which a deleted save's name is too, so a record
// that save left in the slot's folder belongs to no world and would keep the new save's awards from paying: removed.
// The world_boot call beside the profile store's ForgetSlot. A file only, so any thread.
void ForgetSlot(const std::wstring& slot);

}  // namespace coop::award_share
