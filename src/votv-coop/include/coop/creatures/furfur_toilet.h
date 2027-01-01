// coop/creatures/furfur_toilet.h -- the toilet's Furfur at 03:33, one on every screen with whoever sat down.
//
// A use of a toilet at 3:33 bears a `onetime` Furfur at it, which stands and fades (toilet_C). The host's own use is
// the game's own. A guest's game is refused that birth (coop/world/shared_births) and the refusal asks the host
// (ToiletScareAsk), which judges the sender and bears it with that player haunted; every copy is shown fading by the
// host's FurfurState. Game thread.

#pragma once

#include <cstdint>

namespace coop::net {
class Session;
struct ToiletScareAskPayload;
}  // namespace coop::net

namespace coop::furfur_toilet {

void Install(coop::net::Session* session);

// CLIENT: a birth of `cls` by `source`'s code was refused: a toilet's Furfur asks the host for one.
void OnRefusedBirth(void* cls, void* source);

// CLIENT: asks the host for the scare at `toilet`.
void Ask(void* toilet);

// HOST: a guest's ask (the dispatch checked the role, the sender and the size).
void OnAsk(coop::net::Session& session, const coop::net::ToiletScareAskPayload& p, uint8_t senderSlot);

// HOST: a peer left: the slot's budget is full again, and what haunted the leaver ends or goes to the host
// (furfur_haunt::OnPeerLeft).
void OnPeerLeft(uint8_t slot);

// Session end: every budget is full again.
void OnDisconnect();

// For the drill, HOST: the scares born and refused, the last refusal's reason, the last Furfur born, and a slot's
// budget filled so a second ask is judged on its own.
uint32_t DevBorn();
uint32_t DevRefused();
const char* DevWhy();
void* DevLast();
void DevRefill(uint8_t slot);

}  // namespace coop::furfur_toilet
