// coop/creatures/served_player.h -- an actor the host runs for a client answers its player-0 reads with that
// client's puppet (HOST); a look record (Look) does so for a copy's animation, on any peer.
//
// Such an actor's brain runs on the host alone and reads "the player" as player 0, the host. A lane that knows whom it
// serves records it here with the seams it reads through: kerfus_follow, kerfur_command, walker_target (a walking
// mannequin), murderfur_hunt, rufus_hunt, furfur_haunt, slapper_target (a slapper and the tick that bears it), and of
// coop/world storm_target (the outside church's lightning roll), madness_sync, argy_spawner, event_show_sync (the radar
// blip, the jumping alien), cave_rock_sync, easter_sync (the angry bunny), flesh_rain_sync, flyover_sync and spooker_sync.
// Those reads answer that player's puppet: GetPlayerCharacter(0), GetPlayerPawn(0), GetPlayerCameraManager(0) and
// lib.getMainPlayer(), told at the script-body gate (of an Omega only the disc insert's, by the variable it writes);
// the natives by post-hooks whose source is the calling actor. Each seam is armed only while a record needs it, and an
// actor is recorded only while all its seams can answer. Which read is which: docs/coop-dispatch-visibility.md. Nothing
// is written on the puppet: its hand is written only by coop/player/hand_carry, for a get_reports that carries the
// client's disc; one with no disc gets the game's own refusal hint, routed to that client. Game thread.

#pragma once

#include <cstdint>
#include <optional>

#include "ue_wrap/core/types.h"

namespace coop::net { class Session; }

namespace coop::served_player {

// The player-0 reads a robot's Blueprint makes, each through a seam of its own.
enum Seam : uint8_t {
    kPlayerCharacter = 1 << 0,  // GameplayStatics::GetPlayerCharacter, a native post-hook
    kPlayerPawn      = 1 << 1,  // GameplayStatics::GetPlayerPawn, a native post-hook
    kMainPlayer      = 1 << 2,  // lib_C::getMainPlayer, a script-body gate watch: the Omega's disc insert, a walker's,
                                // the murder kerfur's and a Rufus's every read
    kPlayerCamera    = 1 << 3,  // GameplayStatics::GetPlayerCameraManager, a native post-hook answering the puppet's
                                // actor: only for a caller that reads no more than its location
};

// Whether the host's own player, `body`, lives, by its health and the game's dead flag, as coop/creatures/wisp_attack_sync
// asks it. What cannot be read counts as alive. Game thread.
bool HostAlive(void* body);

// On a host, install the post-hooks disarmed and resolve the gate watch once, retiring it until a record
// needs it; on a guest, install the two seams a look record reads through. Idempotent; retried until each
// settles, and a seam this build lacks is said once and not asked again. Game thread.
void Install(coop::net::Session* session);

// Whether every seam in `seams` can answer now (the hooks installed, the watch resolved), and whether one of
// them never will, refused for this process. A lane holds a request while the first is false and the second
// is not. Game thread.
bool SeamsReady(uint8_t seams);
bool SeamsRefused(uint8_t seams);

// HOST: the slot of the living player nearest `at`: 0 for the host's own body, else that of a client with a posed
// puppet. `counts`, when given, says which slots may be picked. None when nobody living may. Game thread.
std::optional<uint8_t> NearestSlot(const ue_wrap::FVector& at, bool (*counts)(uint8_t slot) = nullptr);

// HOST: from now on `robot`'s player-0 reads through `seams` answer `slot`'s puppet (a slot of 0 is the
// host itself: the record goes). False, with no record, while one of those seams is not ready: the robot
// then reads player 0 through all of them. Game thread.
bool Serve(void* robot, uint8_t slot, uint8_t seams);

// What ServedSlot says of a nearest record.
constexpr uint8_t kNearestSlot = 0xFF;

// HOST: from now on `robot`'s reads through `seams` answer the player nearest `anchor` at each read: the host's own
// body (the read left as written) or a living client's posed puppet; a dead player is passed over, and with nobody
// living the read stays as written. For a fixture that reads "the player" only at its rare moment and measures it from a
// point of its own (the shrimp ritual's spawner, from its middle shrimp): nothing is re-picked between reads, and the
// record names no slot, so it outlives a leaver while another guest stays. False as Serve. Game thread.
bool ServeNearest(void* robot, const ue_wrap::FVector& anchor, uint8_t seams);

// HOST: as above for a creature that flies at whoever is near: the point is `robot`'s own place at each read. Game thread.
bool ServeNearest(void* robot, uint8_t seams);

// [dev] What `robot`'s nearest record last answered: the slot its read chose (0, the host's own) and how many reads it
// has answered. Both 0 with no such record. Game thread.
struct Pick {
    uint8_t slot = 0;
    uint32_t count = 0;
};
Pick DevLastPick(void* robot);

// HOST: `robot`'s reads answer player 0 again. Game thread.
void Unserve(void* robot);

// HOST: one act of a client's that the host runs on `robot` (a swing an Ariral hears, coop/world/arir_rep_sync). While it
// stands the reads through `seams` answer `slot`'s puppet, whoever `robot` is served to; after it they answer as before.
// Acts end in the reverse of their order. Game thread.
class ActScope {
public:
    ActScope(void* robot, uint8_t slot, uint8_t seams);
    ~ActScope();
    ActScope(const ActScope&) = delete;
    ActScope& operator=(const ActScope&) = delete;
    bool Serves() const { return serves_; }  // false: that client cannot be answered now
    static bool On(void* robot);             // whether an act stands on `robot`

private:
    bool serves_ = false;
};

// The slot a live `robot` serves, or 0 (the host, no record, or a dead robot's); kNearestSlot for a nearest record.
uint8_t ServedSlot(void* robot);

// A LOOK record, on a host or a guest: `looker`'s (an actor's, or an animation instance's) reads through
// `seams` answer `slot`'s puppet here. `seams` holds kPlayerPawn and kPlayerCamera alone, and `looker` reads no
// more than where that player is and how it moves. Any slot, the host's included; with no posed puppet for it here
// (this machine's own player's among them) the read stays as written. False, with no record, while one of those seams
// is not ready. It outlives a leaver, and goes with `looker` or the session. Game thread.
bool Look(void* looker, uint8_t slot, uint8_t seams);

// `looker`'s reads are as written again. Game thread.
void Unlook(void* looker);

// Drop dead objects' records and arm each seam while a record needs it. Every pump tick. Game thread.
void Tick();

// A peer left: every robot it was served goes back to player 0. A look record stays.
void OnPeerLeft(uint8_t slot);

// Session end: every record goes and every seam is disarmed.
void OnDisconnect();

// How many player-0 reads were answered with a served client this session, for the drills. Game thread.
unsigned long long Answered();

}  // namespace coop::served_player
