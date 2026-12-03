// coop/props/paper_draw_sync.h -- a drawable paper's drawing is the world's, on every peer.
// Gameplay/network layer (principle 7); the engine is reached through ue_wrap::paper_canvas.
//
// A drawable paper (prop_paper_drawable_C) is drawn on through the pencil's drawing screen (ui_paperDraw_C), one player at
// a time (coop/interactables/device_occupancy). Its drawing lived in its render target on the drawer's machine alone. When
// a player's drawing screen closes, its paper's picture (PNG) goes out (PaperImage, chunked): a client's to the host, which
// takes it from a drawer within reach and sends it on; the host's to every client. Each peer draws it over its copy. A
// joiner gets every paper drawn this session at its world-ready. The host's copy is the one its save keeps. Game thread.

#pragma once

#include <cstdint>

namespace coop::net {
class Session;
struct BlobChunkPayload;
}  // namespace coop::net

namespace coop::paper_draw_sync {

// Cache the session. Idempotent.
void Install(coop::net::Session* session);

// Per pump tick: this player's drawing screen, and a picture to send when it closes. Game thread.
void Tick(coop::net::Session& session);

// One part of a paper's picture from `senderSlot`.
void OnChunk(const coop::net::BlobChunkPayload& chunk, int senderSlot);

// HOST: every paper drawn this session, to a joiner at its world-ready.
void SendJoin(int slot);

// The session ended: everything is forgotten.
void OnDisconnect();

}  // namespace coop::paper_draw_sync
