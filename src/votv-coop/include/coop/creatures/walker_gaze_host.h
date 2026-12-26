// coop/creatures/walker_gaze_host.h -- the host's walking mannequin freezes on ANY living player's gaze: the host's and a guest's.
//
// The walker's Blueprint freezes it (`looking`) while it is on screen: its tick reads the HOST's camera with the game's frustum
// test (bpCodeLib.isBoxInFrustum, once) and the mesh's WasRecentlyRendered(3) (twice), and keeps `saw` and its own timer_saw for
// the rest. The host cannot render a guest's screen, so each guest judges the same test on its copy (coop/creatures/walker_gaze)
// and sends the level (WalkerSeen). At the walker's own pinned reads this module answers TRUE while some guest that counts says
// "seen", so the Blueprint's `looking`, `saw` and timer_saw run on that gaze with no write of ours. With none, the native's own
// result stands, which is the host's look. Whom the walker hunts makes no difference.

#pragma once

#include <cstdint>

namespace coop::net {
class Session;
struct WalkerSeenPayload;
}  // namespace coop::net

// WHERE THE LEVEL IS JUDGED. Source and MTA judge a player's view on the server: Source asks the player entity whether a point is
// in its view cone (reference/source-sdk-2013/src/game/server/ai_playerally.cpp:426-433), and MTA stores each player's own camera
// from that player's puresync (reference/mtasa-blue/Server/mods/deathmatch/logic/packets/CPlayerPuresyncPacket.cpp:202-204).
// Here the walker's test is a frustum test plus WasRecentlyRendered, and rendering is per viewer: the host cannot render a
// guest's view, so the guest's own level is taken and trusted as a pose is.
//
// THE TRUST: a guest that sends a false "seen" holds every walker within kWalkerGazeReachCm of its body still, whoever it
// hunts, while it lives; a false "unseen" takes back only its own look.
namespace coop::walker_gaze_host {

// The farthest a guest's body may be from a walker for its look to count: the Blueprint's own 20000 uu hunt range and a margin.
inline constexpr float kWalkerGazeReachCm = 30000.f;

// The host's subscriptions to the target module, once for the process, from the session's first tick. A client pays nothing.
// Game thread.
//
// THE HOOKS: both natives are called by every Blueprint, so each hook's first act is one compare of the calling frame's function
// with the walker's graph. They are armed only while the graph is pinned AND some entry has a bit set: with nobody but the host
// looking, and with a host alone, both natives cost their other callers nothing and the walker is the game's own. They name the
// walker's calls by the offsets they end at (coop/creatures/walker_graph). Host only, game thread inside the engine's call.
// Coop layer.
void Install(coop::net::Session& session);

// A client's word (WalkerSeen) from `senderSlot`, stored for the walker it names; refused for a flag that is not 0 or 1 and for
// a key no held walker has. Game thread.
//
// THE LEVEL: one entry per held walker, a bit per slot, the guest's latest word. It is judged at the read and not at the
// receive: a guest sends changes only, so a word refused on arrival would never come back (a puppet not shown yet counts from
// the moment it lives). A slot counts when its bit is set, its player lives (Registry::LifeOf) and its body is within
// kWalkerGazeReachCm of the walker. A bit ends with its walker and at the slot's leave.
void OnSeen(const coop::net::WalkerSeenPayload& p, uint8_t senderSlot);

// [dev], for the walker drill: the stored word of `slot` for `walker`, false for a walker with no entry. Game thread.
bool SeenBy(void* walker, uint8_t slot);

// A peer left: its bit is cleared in every entry, so the slot's next player starts unseen. Game thread.
void OnPeerLeft(uint8_t slot);

// The session ended: every level is dropped, the hooks are disarmed and the refusals are said. Game thread.
void OnDisconnect();

}  // namespace coop::walker_gaze_host
