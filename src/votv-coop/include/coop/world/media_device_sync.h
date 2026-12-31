// coop/world/media_device_sync.h -- one track, position and play state for a placed radio or TV on every peer, and a TV's
// channel and picture.
//
// Each device plays through its own media player, picks its own next track and starts when its own player presses, so
// the host's is the state: it sends what it reads, and a client's copy is moved to it. A client whose player has the
// device's interface open sends what its player changed; on a copy that cannot open the host's track, a change that picks
// nothing names the host's track and play state. An edit naming a track the host cannot open is answered to that
// client alone with the host's state, marked as a refusal, and the player is told; one that did not stand is answered
// unmarked. A mark names no edit: one that arrives after a newer pick ends that pick's prediction too. A track crosses as a
// hash, and a peer without it in its own catalog, or with the Custom Content rule off, stays silent and says why to a
// player there. The sound stays each peer's own. The shape follows Watchers of the Void's radio lane.
// A TV's screen set to a security camera crosses as the camera lane's key for it, empty for none, and each peer binds
// its own camera of that key by the interface's two calls. A key that names no camera here holds the screen alone.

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

// HOST: a client left. The answers it is owed end with it.
void OnPeerLeft(int slot);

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
//   answersSent    HOST: refused edits answered with the host's state.
//   answersKept    HOST: answers a [dev red] (media_device_answer_off or media_device_send_off) kept back.
struct Counters {
    uint32_t statesSent = 0, sendsRefused = 0, polls = 0, taken = 0, pending = 0, editsSent = 0, editsRefused = 0, watching = 0,
             unsettled = 0;
    uint64_t lastTrack = 0;
    uint32_t answersSent = 0, answersKept = 0;
};
Counters Read();

// What this client's lane holds for the device `key` names, for the drill: the host's state last taken, and what this player
// was told about it. False when no state of the device has come. CLIENT, game thread.
struct Held {
    ue_wrap::media_device::State state;
    bool settled = false;     // the copy has come to the state, or this peer cannot open it
    uint32_t refusals = 0;    // refusals of this client's own edits taken
    bool silentSaid = false;  // the silent line was said, and the copy has not played since
    std::wstring camera;      // the key of the camera the held state's screen shows, empty for none
    uint32_t binds = 0;       // the camera binds the lane itself made on this device
};
bool HeldFor(const std::wstring& key, Held& out);

// The lines this lane says to a client, in the player's language: its refused pick, and a copy silent because the host
// plays a track it cannot open (`contentOff`: because its own Custom Content rule is off).
const char* RefusalLine();
const char* SilentLine(bool contentOff);

// The device a key names on this peer: a keyed radio or TV, or the radio of the ATV an `atv:<key>` names. Null when none.
void* DeviceOf(const std::wstring& key);

// What the host's lane last decided to send for the device `key` names: its state, the running number of the decision (the
// count of states sent plus kept back, so a drill can tell a decision made after its own edit from an older one), and whether
// the [dev red] media_device_send_off kept it back. False when none was made. HOST, game thread.
struct SentRecord {
    ue_wrap::media_device::State state;
    uint32_t number = 0;
    bool keptBack = false;
    std::wstring camera;  // the screen's camera key decided with the state
};
bool LastSent(const std::wstring& key, SentRecord& out);

// Whether every field of a state is one a peer's interface can make: a boundary check, refused whole when it fails. A
// clamp would make the lane act on a value nobody sent. The channel is one of the game's 16 media channels (or -1, none); the
// picture's numbers are bounded far past any slider, so a finite but absurd value cannot reach a material; the time is at
// most a day.
bool InBounds(const coop::net::MediaDeviceStatePayload& p);

}  // namespace coop::media_device_sync
