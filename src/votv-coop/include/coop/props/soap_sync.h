// coop/props/soap_sync.h -- a soap bar's uses are the host's.
//
// A soap bar (prop_food_soap_C) used on a held sponge with no soap takes one of its `soapamount` and soaps the sponge,
// and goes at none; the count is in the bar's save record. The sponge's soap is its holder's own, as the game keeps it:
// a held item is a view actor the hand respawns, its record carries no soap, so the soap lives in the holder's hand. A
// client's use took the count from its own copy alone, so the host's bar and every other copy kept the full count (only
// the last use, which destroys the bar, was asked of the host). Now, on SoapUseAsk and SoapCount:
//   CLIENT -- after its own use took one, asks the host (the bar by its element id).
//   HOST   -- judges it (a sponge in the sender's hand, its body within 6 m of the bar, four a second), takes one from its
//             own bar while more than one is left, and sends the bar's count to every client; after its own use, the same.
//   CLIENT -- writes the host's count on its copy. Game thread.

#pragma once

namespace coop::net {
class Session;
struct SoapCountPayload;
}  // namespace coop::net

namespace coop::soap_sync {

void Install(coop::net::Session* session);
void Tick();

void OnAsk(int senderSlot, const coop::net::SoapCountPayload& p);  // HOST
void OnCount(const coop::net::SoapCountPayload& p);                // CLIENT

void OnDisconnect();

}  // namespace coop::soap_sync
