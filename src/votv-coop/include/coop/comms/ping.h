// coop/comms/ping.h -- a player's ping: the point it looks at, shown to every player as a ring.
//
// Gameplay layer (principle 7). A tap of Alt alone (or the key the ping.key row names: F1, Interface, Ping) traces the
// local player's view ray, unbounded, to its first hit. A hit is the ping: a client asks the host (PingAsk), the
// host takes one per player per cooldown and sends Ping to every client, and runs it itself; every peer then says
// "<nick> has pinged a location." in the chat feed and draws the ring. A miss pings nothing and starts no cooldown.
// The local cooldown is 5 s from a sent ping; the host's own is a little shorter, so a late ask still passes.
//
// The ring is drawn by ui::ping_view over the world (no geometry hides it), in the pinger's nickname colour,
// sized down with distance, and an arrow at the screen's edge points at a ping off screen or behind the
// camera. Update() projects the live pings for the render thread each frame, as coop::nameplate projects
// the plates; nothing is projected while none is live.
#pragma once

#include <cstdint>
#include <string>

namespace coop::net {
class Session;
struct PingAskPayload;
struct PingPayload;
}  // namespace coop::net

namespace coop::ping {

// Session wiring and its end (the live pings and the cooldowns go with it). Game thread.
void Install(coop::net::Session* session);
void OnDisconnect();

// The game window's message, observed only, after our overlay has passed it on to the game: with the key on
// Alt, a tap (down then up with no other key or click between, within a quarter second); on any other key or
// mouse button, its press (not a held key's repeat). Not while the player types: in the chat or another of
// our text fields, or in a game screen that owns the key (coop/input/input_owner). The ask runs at the next
// Update. Never swallows. The window procedure's thread.
void OnWindowMessage(unsigned msg, uintptr_t wParam, intptr_t lParam);

// The ping key as a Windows virtual-key code: VK_MENU (0x12) is the tap of Alt alone, 0 is none. The ping.key
// row's spelling of it: alt, middle, off, a letter or digit as itself, any other key as its number (0x05). An
// unreadable spelling is Alt. Pure.
int KeyFromText(const std::string& text);
std::string KeyText(int vk);
// The key in use now; a set of the row takes effect at once. Any thread.
int KeyVk();

// GAME THREAD, every frame: runs an asked ping, then projects the live pings into the snapshot. Cheap when
// none is live and none is asked.
void Update();

// HOST: a client's ask. CLIENT: the host's ping. Game thread.
void OnAsk(uint8_t senderSlot, const coop::net::PingAskPayload& p);
void OnPing(const coop::net::PingPayload& p);

// One projected ping, for the render thread.
struct Mark {
    float    x = 0.f, y = 0.f;        // viewport pixels, top-left origin; meaningful when inFront
    bool     inFront = false;         // projected in front of the camera
    float    dirX = 0.f, dirY = 0.f;  // the ping's direction on the screen plane (unit; y down), for the arrow
    float    scale = 1.f;             // the ring's size: 1 near, down to a floor far away
    float    ageSec = 0.f;            // since the ping arrived
    float    distM = 0.f;             // from the camera, in metres
    uint32_t colorRGB = 0;            // the pinger's nickname colour (0: white)
};
inline constexpr int   kMaxMarks = 8;
inline constexpr float kLifeSec = 4.f;  // a ping is drawn this long
struct Snapshot {
    int  count = 0;
    Mark marks[kMaxMarks];
};

// The latest projection. Any thread (the render thread reads it).
void GetSnapshot(Snapshot& out);
// A ping is live: the HUD draws this frame. Lock-free, any thread.
bool HasAny();

// For drills, this session: the pings this peer received (host: ran), the asks the host refused, and this
// player's own asks: sent, dropped on the cooldown, or with a view ray that hit nothing. Game thread.
struct Counts {
    uint32_t received = 0;
    uint32_t refused = 0;
    uint32_t sent = 0;
    uint32_t onCooldown = 0;
    uint32_t missed = 0;
};
Counts GetCounts();

// For drills: the point of `slot`'s latest ping while it is drawn. Game thread.
bool LiveAt(uint8_t slot, float out[3]);

// For drills: the ping key as the row spells it, in place of the row (nothing is saved). Game thread.
void SetKey(const char* name);

// For drills: ping the point `at` as this player's own ping would (the trace skipped). False on the local
// cooldown or with no session. Game thread.
bool PingAt(float x, float y, float z);

}  // namespace coop::ping
