// coop/photo/photo_flash_sync.h -- a camera's shutter and flash are seen and heard by every player.
//
// The gamemode's photo, which every camera's click calls on its taker's machine, plays the shutter (`digcam`) as a 2D
// sound and, with the camera's flash on, spawns a cameraFlash_C at the camera; nobody else heard or saw either. Now:
//   HOST   -- after its own photo, sends EventCue 139 (no flash) or 140 (flash) at the camera to every client; a
//             client's PhotoFlashAsk is judged (the taker's body within 6 m of the camera, two a second), shown here and
//             sent on to every other client the same way.
//   CLIENT -- after its own photo, sends PhotoFlashAsk with the camera's place and flash; the host's cue plays the
//             shutter at the camera's place and, with a flash, spawns the game's own cameraFlash_C there. Game thread.

#pragma once

#include <cstdint>

namespace coop::net {
class Session;
struct EventCuePayload;
struct PhotoFlashAskPayload;
}  // namespace coop::net

namespace coop::photo_flash_sync {

inline constexpr uint32_t kCueShutter = 139;       // a photo taken at x, y, z
inline constexpr uint32_t kCueShutterFlash = 140;  // one taken with the flash

void Install(coop::net::Session* session);

void OnAsk(int senderSlot, const coop::net::PhotoFlashAskPayload& p);  // HOST
bool OnCue(const coop::net::EventCuePayload& p);                       // CLIENT: true when the cue was this lane's

// HOST: told the slot of each client's photo that OnAsk accepted, after it is shown and sent on. One pointer, null by
// default; a null clears it. Game thread.
using AcceptedListener = void (*)(int slot);
void SetAcceptedListener(AcceptedListener fn);

void OnDisconnect();

// What this peer has played of other players' photos, for the [dev] event cue drill: the shutters whose play call was made
// (the sound asset found) and the flashes whose actor was spawned. A read. Game thread.
struct Counts {
    uint32_t shutters = 0;
    uint32_t flashes = 0;
    uint32_t asked = 0;    // CLIENT: the asks sent for this peer's own photos
};
Counts Read();

}  // namespace coop::photo_flash_sync
