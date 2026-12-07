// coop/world/media_device_sync.h -- one track, position and play state for a placed radio or TV on every peer, and a TV's
// channel and picture.
//
// Each device plays through its own media player, picks its own next track and starts when its own player presses, so
// the host's is the state: it sends what it reads, and a client's copy is moved to it. A client whose player has the
// device's interface open sends what its player changed. A track crosses as a hash, and a peer without it in its own
// catalog, or with the Custom Content rule off, stays silent. The sound stays each peer's own. The shape follows Watchers
// of the Void's radio lane.

#pragma once

#include "ue_wrap/world/media_device.h"

#include <cstdint>
#include <string>

namespace coop::net {
class Session;
struct MediaDeviceStatePayload;
}  // namespace coop::net

namespace coop::media_device_sync {

void Install(coop::net::Session* session);

// Per gameplay tick: the poll, four times a second. Game thread.
void Tick();

// The host's state of a device, or on the host a client's edit. Validated at the router.
void OnState(int senderSlot, const coop::net::MediaDeviceStatePayload& p);

// HOST: a joiner reached its ready edge. Every device goes out again, to that slot alone.
void QueueConnectBroadcastForSlot(int slot);

void OnDisconnect();

// What the lane has decided, for the media device drill (harness/autotest/autotest_media), which ends each step on one of
// these. A session's end clears them. Game thread.
//   statesSent     HOST: states sent, a change, a heartbeat or a joiner's resend.
//   sendsRefused   HOST: states the [dev red] media_device_send_off kept back.
//   polls          HOST: polls run.
//   taken          a client's edits the host took, and on a client the host's states it took.
//   pending        HOST: edits whose track is still opening.
//   editsSent      CLIENT: what its player changed, asked of the host.
//   editsRefused   CLIENT: edits the [dev red] media_device_edit_off kept back.
//   watching       CLIENT: times a device with the interface open was first read.
//   unsettled      CLIENT: devices whose copy has not come to the state it holds.
//   lastTrack      CLIENT: the track of the last state taken.
struct Counters {
    uint32_t statesSent = 0, sendsRefused = 0, polls = 0, taken = 0, pending = 0, editsSent = 0, editsRefused = 0, watching = 0,
             unsettled = 0;
    uint64_t lastTrack = 0;
};
Counters Read();

// The device a key names on this peer: a keyed radio or TV, or the radio of the ATV an `atv:<key>` names. Null when none.
void* DeviceOf(const std::wstring& key);

// What the host's lane last decided to send for the device `key` names: its state, the running number of the decision (the
// count of states sent plus kept back, so a drill can tell a decision made after its own edit from an older one), and whether
// the [dev red] media_device_send_off kept it back. False when none was made. HOST, game thread.
struct SentRecord {
    ue_wrap::media_device::State state;
    uint32_t number = 0;
    bool keptBack = false;
};
bool LastSent(const std::wstring& key, SentRecord& out);

// Whether every field of a state is one a peer's interface can make: a boundary check, refused whole when it fails. A
// clamp would make the lane act on a value nobody sent. The channel is one of the game's 16 media channels (or -1, none); the
// picture's numbers are bounded far past any slider, so a finite but absurd value cannot reach a material; the time is at
// most a day.
bool InBounds(const coop::net::MediaDeviceStatePayload& p);

}  // namespace coop::media_device_sync
