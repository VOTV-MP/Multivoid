// coop/comms/ping.h -- a player's ping: the spot he looks at, marked for every player for a few seconds.
//
// Gameplay layer. A press asks (Ask) and Update traces the local view ray to its first hit. A client sends the point to the
// host, the host judges it and sends the mark to every client, the asker included, so a client shows its own ping only once
// the host has taken it; the host's own ping goes the same way without the judging. One live mark per player: a new one
// replaces the last. Update projects the live marks onto the screen for the ui; nothing is projected while none lives.

#pragma once

#include "coop/player/slot_count.h"

#include <cstdint>

namespace coop::net {
class Session;
struct PingAskPayload;
struct PingPayload;
}  // namespace coop::net

namespace coop::ping {

inline constexpr float kLifeSec = 4.f;  // a mark is shown this long

// Why the host refuses a client's ask.
enum class Refusal : uint8_t { Size, NotHost, Slot, NotReady, Point, Rate, Count };

// Session wiring. Game thread, as everything here.
void Install(coop::net::Session* session);
// Once, at boot: reads ping.key and follows its changes.
void SubscribeRows();
// The local player pressed the key: the next Update traces and sends. The window procedure calls it on the game thread.
void Ask();
// Every tick: the asked ping, the marks' ends and their projection.
void Update();
// The projection alone, for a frame without an Update: nothing is asked, sent or ended, and a mark past its life is
// left out.
void ProjectMarks();

// HOST: a client's ask, from `senderSlot`. CLIENT: the host's mark.
void OnAsk(int senderSlot, const coop::net::PingAskPayload& p);
void OnPing(const coop::net::PingPayload& p);
// An ask refused before OnAsk could read it (its size).
void NoteRefused(int senderSlot, Refusal why);

// A peer left a running session: its mark ends. The session's own end is OnDisconnect's.
void OnPeerLeft(int slot);
void OnDisconnect();

// One live mark as the view draws it.
struct Mark {
    uint8_t  slot = 0;                // whose mark
    bool     inFront = false;         // projected in front of the camera
    float    x = 0.f, y = 0.f;        // viewport pixels, top-left origin; meaningful when inFront
    float    dirX = 0.f, dirY = 0.f;  // its direction on the screen plane (unit, y down), for the arrow
    float    scale = 1.f;             // the ripples' size: 1 near, down to a floor far away
    float    ageSec = 0.f;            // since the mark arrived
    float    distM = 0.f;             // from the camera, in metres
    uint32_t colorRGB = 0;            // the player's own nickname colour; 0 = he has none
};
struct Marks {
    int  count = 0;
    Mark marks[coop::players::kMaxPeers];
};
// The marks of the last Update or ProjectMarks.
const Marks& Current();

// For drills: the asks refused for `why` this session, and the point of `slot`'s live mark (false when it has none).
uint32_t Refused(Refusal why);
bool LiveAt(int slot, float out[3]);
// For drills: how `slot`'s last ended mark ended and its age then; false when none has ended since the process began.
bool LastEnd(int slot, const char*& cause, float& ageSec);

// The key the ping.key row names, as a Windows key code; 0 = no key, and before SubscribeRows. It follows a change of the
// row by the config's notice, which the game thread runs after the write. Reads no file. Any thread.
int KeyVk();

}  // namespace coop::ping
