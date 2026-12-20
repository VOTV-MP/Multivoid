// coop/props/rdrone_sync.h -- the player-piloted recon drone (prop_rdrone_C) is host-authoritative:
// where it flies, whether it is active, charging or lit, and its battery charge. A client refuses
// ReceiveTick and move on its copy so only the host integrates flight forces and energy; a client's
// power switch (action 8) and light toggle (alight) are cancelled and sent as RdroneIntent, and its
// laptop flight controls (move) are cancelled and forwarded as RdroneControl while it holds the
// laptop claim. The host claims an active drone onto coop/props/prop_drive_host so every peer sees
// it fly, and publishes RdroneState on state or energy changes and to late joiners.

#pragma once

#include <cstdint>

namespace coop::net {
class Session;
struct RdroneStatePayload;
struct RdroneIntentPayload;
struct RdroneControlPayload;
}  // namespace coop::net

namespace coop::rdrone_sync {

void Install(coop::net::Session* session);
void Tick();
void SendJoinSnapshotForSlot(int slot);
void OnIntent(int senderSlot, const coop::net::RdroneIntentPayload& p);
void OnControl(int senderSlot, const coop::net::RdroneControlPayload& p);
void OnState(const coop::net::RdroneStatePayload& p);
void OnBound(uint32_t eid, void* actor, const wchar_t* cls);
void OnClientWorldReady();
void OnDisconnect();

}  // namespace coop::rdrone_sync
