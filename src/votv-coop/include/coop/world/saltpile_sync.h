// coop/world/saltpile_sync.h -- salt piles spawned by the salt event appear on every peer.
//
// saltpile_C derives from actor_save_C (no BeginPlay, no Tick). Its only function is dropHeart(),
// which spawns a goregib_o prop_C at the pile's heart component and hides the heart. Because
// runEvent("salt") is host-only (kNoReplayRows) and no lane carries saltpile_C, clients never saw
// the piles.
//   HOST   -- polls live saltpile_C actors every 500 ms and sends each new pile's rotation and
//             location (EventCue 145 then 146); watches dropHeart and relays EventCue 147 so
//             clients hide the heart (the dropped goregib_o prop rides the prop lane). SendJoin
//             replays live piles (and hidden-heart state) to a joiner.
//   CLIENT -- refuses local dropHeart so no duplicate goregib_o prop spawns; spawns a mirror
//             saltpile_C at the host's transform on cue 146 (unless one is already within 50 cm)
//             and hides its heart component on cue 147. Game thread.

#pragma once

#include <cstdint>

namespace coop::net {
class Session;
struct EventCuePayload;
}  // namespace coop::net

namespace coop::saltpile_sync {

// Append-only EventCue ids (142-144 are reserved by arir_ship_sync).
inline constexpr uint32_t kCueSaltPileRot       = 145;  // x = pitch, y = yaw, z = roll (sent before At)
inline constexpr uint32_t kCueSaltPileAt        = 146;  // x, y, z = world location; spawns copy if absent
inline constexpr uint32_t kCueSaltPileDropHeart = 147;  // x, y, z = world location; hides heart component

void Install(coop::net::Session* session);

// Registers the watch, polls host saltpiles, retries queued client spawns. Game thread.
void Tick();

// Client receiver: true when the cue belongs to this lane.
bool OnCue(const coop::net::EventCuePayload& p);

// HOST: replays all live saltpiles to a joining slot at world-ready. Game thread.
void SendJoin(int slot);

void OnDisconnect();

}  // namespace coop::saltpile_sync
