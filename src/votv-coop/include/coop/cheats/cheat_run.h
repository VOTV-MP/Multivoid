// coop/cheats/cheat_run.h -- the host's three cheats and the one place they are judged and run: spawn props, change
// the balance, fire a game event. The host's own panels and a player's request both end here, so a cheat means the
// same thing whoever asked, and the world is written by the host alone.
//
// A request from a player (`senderSlot` >= 1) arrives judged for the sender's cheats right (coop/cheats/cheat_rights)
// and is judged here: the bounds on the numbers, the item against the game's own list and against what a player is not
// offered (ItemOpenToPlayers, and by the row's class the characters no lane shows), the point, the maps the two stand in
// and how many creatures guests hold (DecidePointAsk), the target against the session, and an event against OpenToPlayers
// (only a Safe event outside the story is a player's). The host's own act (slot 0) is judged only for shape. Nothing is
// sent here; the writes ride the existing lanes (the prop lane expresses a spawned prop, the creature lane a creature, the
// balance lane mirrors a credit, the event watch broadcasts a fire). Game thread, on the host or in a solo game.

#pragma once

#include "coop/dev/event_trigger.h"
#include "coop/net/protocol.h"
#include "ue_wrap/core/types.h"

#include <string>

namespace coop::cheats {

// One cheat as asked, from the host's panel or a player's wire request.
struct Request {
    coop::net::CheatOp op = coop::net::CheatOp::SpawnItem;
    std::string name;      // SpawnItem: the prop; Event: the event
    int count = 1;         // SpawnItem
    int target = coop::net::kCheatInFront;   // SpawnItem: kCheatInFront, kCheatAtPoint or a slot
    ue_wrap::FVector at{};                   // SpawnItem at a point: where, and facing
    float yaw = 0.f;
    int amount = 0;        // Points, signed
};

// What came of it; `done` is how many props were spawned (SpawnItem), else 0; `points` is what an Ok Points request
// really moved, signed (a removal stops at zero), else 0; `name` is an Ok SpawnItem's prop as the game's list spells it.
struct Outcome {
    coop::net::CheatReason reason = coop::net::CheatReason::Failed;
    int done = 0;
    int points = 0;
    std::string name;
    bool modeRefused = false;   // Refused because the game's mode does not allow it (RefusedByMode); this machine's own
};

// The farthest a guest's point may lie from his body, cm: the spawn tool's trace is 1000 m.
inline constexpr float kPointReachCm = 102000.f;
// The most creatures and world actors alive that guests asked for, all guests together: the creature pose datagram carries
// 31, and the world's own need the rest (kMaxNpcBatchEntries).
inline constexpr int kGuestSharedMax = 16;

// What the host answers a guest's ask for spawns that nothing else refused: `visits` and `hostVisits` whether the asker or
// the host stands in another map (NotReady), `finite` and `distanceCm` the asked point's numbers and how far it lies from
// his body, true and 0 for an ask that names none (BadRequest), `count` the creatures and world actors the ask would add, 0
// for anything else, and `alive` the guests' ones alive (TooMany, the ask served whole or not at all). Pure.
coop::net::CheatReason DecidePointAsk(bool visits, bool hostVisits, bool finite, float distanceCm, int count, int alive);

// HOST: the creatures and world actors guests asked for that are alive; the dead leave the list here. Game thread.
int GuestSharedAlive();
// The session ended: the count starts over, and the creatures stay. Game thread.
void ForgetGuestShared();

// DecidePointAsk over its table, once per process; true when every row held.
bool RunSpawnRulesSelftest();

// Judge and run `r` for `senderSlot` (0 = the host's own act, 1.. = a player's request, whose rights are already
// judged); Refused for an event or a prop a player is not offered. Game thread.
Outcome Run(const Request& r, int senderSlot);

// True for an event a player may fire: its risk is Safe and it is not a story event. The one rule: the host's judge
// and a player's pane both ask it, of the table's row. Any thread.
bool OpenToPlayers(const coop::dev::event_trigger::EventInfo& ev);

// True for a row a player may spawn by its name: not one of the explosives, nor one that ends the game of whom it
// touches. The one rule, like OpenToPlayers: the host's judge refuses what this denies and a player's lists do not show
// it. Any thread.
bool ItemOpenToPlayers(const std::string& name);

// True for a class the spawner does not make in this world's mode, for the host or a player: the super physgun (or a child
// of it) where the gamemode has no weapons, as its begin play closes the game there. False when the gamemode does not
// read. hasWeapon is read only, so nothing the game gates opens. Game thread.
bool RefusedByMode(void* cls);

}  // namespace coop::cheats
