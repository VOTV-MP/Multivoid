// coop/interactables/window_stroke_sync.h -- the base's big bay window (Ad_window_C), whose dirt is a
// render target wiped one sponge dab at a time, replicated as dabs on ReliableKind::WindowStroke.
// Gameplay/network layer (principle 7); the engine is reached only through ue_wrap::window_canvas.
//
// SYMMETRIC, presser-authored. A stroke runs only on the peer whose camera launched it, so that
// peer observes its own dab (a Func post-hook on UCanvas::K2_DrawMaterial filtered to a window frame
// with an open stroke session), reads the held sponge's brush and sends the dab. Every other peer
// replays it through the window's own Canvas session, and the host relays a client's dab to the
// other clients, so the host's world -- and its save -- carries every peer's wipes. A joiner gets the
// window as it was in the host's transferred save.
// Known limits: a thrown sponge's dab is not sent (no hand to read its brush from); on the host its
// place goes to the grime lane, which sends that part of the picture (coop/interactables/window_dirt_sync), and
// dabs that arrive while a signal plays wait for playback to end. The periodic dirt splotch is the host's alone: a
// native pre-hook on the same K2_DrawMaterial reads the draw its `dirty` issues (place, size, rotation), sent as a
// WindowSplotch, which every client draws in turn with the dabs, through the same session.

#pragma once

#include <cstdint>

namespace coop::net {
class Session;
struct WindowStrokePayload;
struct WindowSplotchPayload;
}  // namespace coop::net

namespace coop::window_stroke_sync {

// Store the session and register the window with the shared scan. Idempotent. Game thread.
void Install(coop::net::Session* session);

// A WindowStroke arrived (payload already range-checked by the dispatch): queue the dab for replay.
void OnReliable(const coop::net::WindowStrokePayload& payload, uint8_t senderPeerSlot);

// CLIENT: a WindowSplotch arrived (range-checked by the dispatch): queue it with the dabs.
void OnSplotch(const coop::net::WindowSplotchPayload& payload);

// Per net-pump tick: install the stroke observer once, send observed dabs, replay received ones.
void Tick();

// The window this lane found in the current world, or null. Game thread.
void* Window();

// Dabs drawn on this peer's window since the session began: `local` its own player's (sent or not), else
// every one, its own and those replayed. Game thread.
uint64_t DabsDrawn(bool local);

// Session teardown: drop queued dabs and release the brush material.
void OnDisconnect();

}  // namespace coop::window_stroke_sync
