// coop/interactables/window_draw_stream.h -- the base's big bay window (Ad_window_C), whose dirt is a render target, as ONE draw stream
// the host numbers (MTA's ordered element stream; Source's baseline plus deltas). Gameplay/network layer (principle 7); the engine is
// reached only through ue_wrap::window_canvas.
//
// HOST-AUTHORED. The host is the window's only drawer: a pre hook on K2_DrawMaterial (window_draw_hook.cpp) reads every draw its window
// makes -- the dirt splotch its timer rolls, a sponge's dab held or thrown or unheld, the replay of a client's dab -- numbers it, and
// the Tick sends it to every world-ready client as ReliableKind::WindowDraw in seq order. A client draws each through the window's own
// Canvas session. On a client the window's own dirt timer is refused (a script-gate watch on `dirtify`) and every draw of its own is
// cancelled but the dab of a sponge its physics owns (held, or thrown and simulated here): that one stays on its canvas at once,
// goes to the host as a WindowStroke intent, and its echo in the stream is skipped by {origin slot, client seq}.
//
// ORDER. A predicted dab may land before a host draw whose seq is earlier; two clean dabs of one brush differ by 1/255 where
// they overlap, so the reorder is counted, never repaired (Stats::reordered). Draws that arrive while a signal plays wait for it.

#pragma once

#include <cstdint>

namespace coop::net {
class Session;
struct WindowStrokePayload;
struct WindowDrawPayload;
}  // namespace coop::net

namespace coop::window_draw_stream {

// Store the session and register the window with the shared scan. Idempotent. Game thread.
void Install(coop::net::Session* session);

// HOST: a client's dab arrived (payload already range-checked by the dispatch): queue it to be drawn on the host's window.
void OnIntent(const coop::net::WindowStrokePayload& payload, uint8_t senderPeerSlot);

// CLIENT: a draw of the host's stream arrived (payload already range-checked by the dispatch): queue it to be drawn here.
void OnDraw(const coop::net::WindowDrawPayload& payload);

// Per net-pump tick: install the hook once, send the host's numbered draws (host) or this client's own dabs (client), draw what arrived.
void Tick();

// Session teardown: drop queued draws and release the brush material.
void OnDisconnect();

// HOST: slot `slot` left: its queued dabs and its dab budget go, so the next occupant starts clean.
void OnPeerLeft(int slot);

// CLIENT: this peer announced its world ready, so the host pushes the window's picture: the wait the backstop ask counts from begins now.
void OnClientWorldReady();

// The window and the key (the portable identity's hash) the picture kind and the wire name it by; null and 0 until the scan has found it.
void* Window();
uint64_t WindowKey();

// CLIENT: no picture of the window has landed in this life yet, or none since a gap: the stream's draws wait for it.
bool AwaitingPicture();

// CLIENT: the host's picture of the window, reflecting the stream up to `seq`, was drawn (the picture kind's apply).
void OnPictureApplied(uint32_t seq);

// CLIENT: whether a picture that has arrived is wanted (the stream is behind). A picture that arrives otherwise is a duplicate, and is not drawn.
bool AcceptsPicture();

// Nothing of the window's stream is waiting on this peer: no draw queued or unsent, and no picture awaited. A drill's quiet. Game thread.
bool Settled();

// What a drill reads. Game thread.
struct Stats {
    uint32_t hostSeq = 0;         // HOST: the window's draw count
    uint32_t lastSeq = 0;         // CLIENT: the seq of the last draw of the stream applied or skipped
    uint64_t sent = 0;            // HOST: WindowDraw sent; CLIENT: intents sent
    uint64_t devDropped = 0;      // HOST: the draw window_drop_one left out of the only world-ready client's copy (sent to no one, on purpose)
    uint64_t applied = 0;         // draws drawn from the wire (host: replays of a client's dab)
    uint64_t echoSkipped = 0;     // CLIENT: own dabs the stream returned and the client did not redraw
    uint64_t reordered = 0;       // CLIENT: echoes skipped after a foreign draw had been applied since the dab (an order the host's differs from)
    uint64_t cancelled = 0;       // CLIENT: draws on the window cancelled (the host's stream carries them)
    uint64_t dirtifyRefused = 0;  // CLIENT: the window's own dirt timer refused
    uint64_t hostLost = 0;        // HOST: numbered draws that never left (the queue was full)
    uint64_t unreadOpac = 0;      // HOST: draws whose brush scalars did not read
    uint64_t wrongKey = 0;        // draws for a window other than this one's
    uint64_t intentsRefused = 0;  // HOST: client dabs refused (past the slot's rate, out of the window's reach, or its queue full)
    uint64_t pictures = 0;        // CLIENT: pictures of the window drawn
    uint64_t gaps = 0;            // CLIENT: gaps seen in the stream (a draw whose seq skipped, or a hole behind a picture)
    uint64_t wantsSent = 0;       // CLIENT: asks for the picture sent
    uint64_t wantsSuppressed = 0; // CLIENT: asks the red arm left unsent
    uint64_t heldDraws = 0;       // CLIENT: draws of the stream that arrived while a picture was awaited
    uint64_t pictureRegressions = 0;  // CLIENT: pictures that landed at a position below a draw already drawn (a defect, never normal)
    uint32_t regressedFrom = 0;   // CLIENT: the highest draw seq drawn when the first such picture landed
    uint32_t regressedTo = 0;     // CLIENT: that first picture's stream position
};
Stats StatsNow();

}  // namespace coop::window_draw_stream
