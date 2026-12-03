// coop/building/building_ask.h -- a client's building acts, asked of the host and done there.
//
// The building lane (coop/building) cancels a client's own wall, nail and poster act with a hint (building_inert); this lane
// asks the host instead, which checks the sender's reach and does the act as the game's body does, and the building lane
// carries the piece to every peer. A wall builder's addWall and a poster's put are cancelled here and sent as their spawn
// (class, component transform, fields; a put also names its item, which the host ends). A poster's take runs here (the
// hand takes the item, this copy goes) and the host ends its poster; its picker runs here (custom_picture_sync). A nail
// act (the hand nail's press, tryGetNail) runs here: the nail it makes is read once its ends are set, sent, and ended here
// without its drop, and the host makes it from the record and ties it (processKeys). A hit on a nail copy, a hit on a wall
// copy by this player or what it holds, and a wallfixer's fix of a copy not whole are sent, and the host runs its own's.
// Off while the building_state_drill runs, so its h8 judges the building lane. CLIENT and HOST, game thread.

#pragma once

namespace coop::net {
class Session;
struct BlobChunkPayload;
}  // namespace coop::net

namespace coop::building_ask {

void Install(coop::net::Session* session);

// The nail read after an allowed nail act, the wall-hit watch, the assembler's sweep.
void Tick();

// HOST: a client's ask (ReliableKind::BuildingAsk, chunked).
void OnChunk(const coop::net::BlobChunkPayload& p, int senderSlot);

void OnPeerLeftSlot(int slot);
void OnDisconnect();

}  // namespace coop::building_ask
