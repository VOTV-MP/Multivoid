// coop/moderation/cremate.h -- the /cremate verb: the host sends a player to the crematorium, and the game's own burn
// does the rest.
//
// The host opens the nearest cremator's door and orders the player to its firebox with the TeleportClient order. The
// cremator's burn volume taking the player's puppet in is the landing; the host then shuts the door and, when the
// machine is idle, pulls its lever. The machine kills the player on the player's own screen, the host reads that death
// off the pose stream and ends the player's session with the Cremated end reason, but only for a death the player's
// burning bit had announced first. The caller's right, and that the target is no moderator now (the host's own trip
// apart), is asked again before the lever and before the kick. What happens
// is told to the caller and to the other admins as plain lines. This file reaches the commands layer only through the
// functions it is handed: the reply, the log, and the order's stillMay. Game thread throughout.

#pragma once

#include "coop/moderation/moderation.h"
#include "coop/permissions/action_log.h"
#include "coop/permissions/moderators.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace coop::moderation::cremate {

using coop::permissions::moderators::TripStands;

// Where a reply line goes: a seat and the occupancy generation it was addressed at. Slot 0 or below is the host's own
// feed. The transport drops a line to a seat whose occupant changed.
struct ReplySeat {
    int      slot = -1;
    uint32_t generation = 0;
};

// One reply line to a seat, now or later.
using ReplyFn = void (*)(const ReplySeat& to, std::string_view line);

// Writes an admin action to the moderation action log.
using LogFn = void (*)(const coop::permissions::Action& action);

// A /cremate, as the command layer hands it over.
struct Order {
    PlayerToken            target;
    std::string            targetNick;  // how the lines name the target, after it left too
    std::string            callerNick;  // who sent the player: the kick's detail names them
    bool                   byGuest = false;  // a friend sent them: the kick names its maker as a kick does
    ReplySeat              caller;      // told every outcome
    std::vector<ReplySeat> told;        // the other admins, told the same outcome lines
    coop::permissions::Action kickRecord;  // written to the action log when the trip ends in the kick
    std::string            targetId;  // the target's proved id, read at the order
    // Whether this trip still stands. Asked where the trip acts, never per tick: before the machine is started and
    // before the kick. Null answers CallerMayNot: a trip nobody vouches for ends without the fire.
    TripStands (*stillMay)(const ReplySeat& caller, std::string_view targetId) = nullptr;
};

// Started: the trip is under way. The rest refuse and do nothing. NoSession: no running hosted session. Gone: the
// token's seat changed hands. Joining: no puppet yet, the first pose has not arrived.
// NotAlive: the puppet's health reads zero. Busy: the target is already on a trip.
// NoCremator: none with a firebox is loaded. CrematorBusy: another trip holds the nearest cremator. NotWatched: its
// burn volume's begin-overlap is not watched (yet), so a landing could not be seen. DoorStuck: its door's open did not
// run. NotSent: the puppet's position, the cremator's rotation or the order itself was unavailable (the log says
// which).
enum class Result : uint8_t {
    Started, NoSession, Gone, Joining, NotAlive, Busy, NoCremator, CrematorBusy, NotWatched, DoorStuck, NotSent
};

// Who holds the cremator a CrematorBusy refusal found taken, and whether that trip's target has landed in it.
struct Holder {
    std::string nick;
    bool        landed = false;
};

// Sends `order.target` to the nearest cremator. `reply` carries every later line; `log` receives `order.kickRecord`
// when the trip ends in the kick (null records nothing). `holder` is filled with CrematorBusy, when given.
Result Start(const Order& order, ReplyFn reply, LogFn log, Holder* holder = nullptr);

// Registers the listeners (the pose receive's life edge and fresh pose, the burn volume's begin-overlap, the host's
// lever run), once per session start. Game thread.
void Install();

// Retries the begin-overlap watch until it is registered, ends a trip whose cremator is gone, then drains what the
// listeners recorded and moves each trip. Game thread, once per pump tick.
void Tick();

// The slot's occupant left: its trip ends ("left before the end"), unless the session itself is ending, when it is
// dropped without a line. A caller's departure is not acted on here: the trip goes on until its next question to
// stillMay, and the transport drops the lines to the old seat.
void OnDisconnectSlot(int slot);

// The session ended: every trip is dropped without a line.
void OnDisconnect();

}  // namespace coop::moderation::cremate
