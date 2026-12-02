// coop/world/soltomia_sync.h -- the garage Soltomia shows and throws its sponge on every player's machine.
//
// soltomiaCleaning_C (the soltoClean event, day 34) is spawned in the garage by its event on the host alone, hidden. Its
// begin play cleans the ATV; a player in its box shows it, pulls the ATV into the garage, shuts the garage door and
// unjams the base's doors; the door opened, it plays its montage, whose throw hides its mesh, throws a
// prop_sponge_solto_C and frees the ATV, and it ends at the montage's end. The ATV, the doors and the sponge reach a
// client through their own lanes; the Soltomia did not, so a client saw its ATV move and a sponge appear from nothing.
// HOST: its box's run, once it is shown, is sent once per Soltomia (EventCue 111 its yaw, then 110 its place), and each
// `opened` while it is active (112), and its end (131). The cue carries no id, so the lane mirrors one Soltomia: the
// first active one.
// CLIENT: a copy spawns there, its begin play, box and end refused, and shows as the game's run shows it: its mesh, its
// squeak, its dust and its talk; at 112 it plays the montage, and the sponge its throw makes is ended at its birth,
// since the host's crosses; at 131 the copy ends if its own montage has not. A show for a copy already live moves nothing, and a place or yaw that is not finite spawns
// nothing. Game thread.

#pragma once

#include <cstdint>

namespace coop::net {
class Session;
struct EventCuePayload;
}  // namespace coop::net

namespace coop::soltomia_sync {

// The EventCue ids; the cue registry's ids are append-only.
inline constexpr uint32_t kCueSoltomiaShow = 110;   // its place, after its yaw
inline constexpr uint32_t kCueSoltomiaYaw = 111;    // x = the yaw
inline constexpr uint32_t kCueSoltomiaOpened = 112;
inline constexpr uint32_t kCueSoltomiaEnd = 131;    // the host's Soltomia ended: the copy ends with it

void Install(coop::net::Session* session);

// The watches and the hook, retried until registered, and a client's copy's births ended. Game thread, once a tick.
void Tick();

// A client's receiver: true when the cue was this lane's.
bool OnCue(const coop::net::EventCuePayload& p);

// HOST, game thread, at a joiner's world-ready (the connect replay): reads the host's Soltomia as it stands and sends that
// slot alone what its copy needs. No latch: a Soltomia shown before the lane's watches were live is answered too.
//   row 1  none, or spawned and not yet shown (its box's run sends to everyone later)    nothing
//   row 2  shown, no montage playing                                                       111, 110
//   row 3  shown, its montage playing, the sponge it holds still visible                  111, 110, 112 (the copy plays the
//          montage from its start; its throw's sponge is ended at birth)
//   row 4  its montage playing, the sponge thrown                                           nothing
// The row it chose, and the cues it sent, are logged.
void SendJoin(int slot);

void OnDisconnect();

// The Soltomia drill's reads of the lane (coop/dev/soltomia_drill). Game thread.
namespace dev {

// CLIENT: whether this lane's copy is live, its place and yaw, and whether its montage plays. All zero when it is not.
void CopyState(bool& live, float& x, float& y, float& z, float& yaw, bool& montagePlaying);

// CLIENT: the props this copy's throws made that the lane ended, since the session began.
uint32_t CopyBirthsEnded();

// CLIENT: the shows the lane dropped for a copy that was already live, since the session began.
uint32_t ShowsIgnored();

// HOST: the box runs seen while the Soltomia was active, counted before the once-per-Soltomia dedupe decides, since the
// session began.
uint32_t BoxPosts();

// HOST: the row (1-4, see SendJoin) the last joiner's answer chose; 0 before any.
int LastJoinRow();

// CLIENT: the copy plays no montage at 112 from now on (until the session ends), so only cue 131 can end it: the end arm of
// the drill, whose red is the host's soltomia_end_off.
void HoldCopyStill();

// HOST: the Soltomia a joiner would be answered from: whether one is live, whether it is active, whether the sponge it
// holds is visible, and whether its montage plays.
void HostState(bool& live, bool& active, bool& spongeVisible, bool& montagePlaying);

}  // namespace dev

}  // namespace coop::soltomia_sync
