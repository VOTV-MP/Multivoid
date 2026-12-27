// coop/creatures/kerfur_command_take.h -- "take the object" on a kerfur Omega: a guest hands it an item and takes it
// back, both done by the host. The game has one action for both; a guest's press is a take-back when its copy holds
// something, else a give of what the hand holds. A give goes by the game's own drop and is asked of the host once the
// item has its element id, so the item is at any moment in one place: hand, world or kerfur. The command itself is
// kerfur_command's; this file names no part of it. Game thread.

#pragma once

#include "coop/net/protocol.h"  // KerfurRefusal

#include <cstdint>
#include <optional>

namespace coop::net { class Session; }

namespace coop::kerfur_command_take {

// What a guest's press asks of its caller.
enum class Press : uint8_t {
    Return,       // ask the host for what the kerfur holds
    Nothing,      // nothing to send now: the item was dropped, an earlier give still stands, or the hand is empty
    Unavailable,  // the item cannot be dropped now; tell the player
};

// CLIENT: a press of "take the object" on the copy `kerfur`; `holds`: the copy holds something or waits for what it
// holds. A give drops the hand's item here and is handed out by TakeReady.
Press ClientPress(void* kerfur, bool holds);

// CLIENT: a give whose item has its element id, to be sent now.
struct Give {
    void* kerfur = nullptr;  // this machine's copy
    uint32_t propEid = 0;
};

// CLIENT: an item bound at `eid`.
void OnPropBound(uint32_t eid, void* actor);

// CLIENT, per tick: the pending give once it can go; it ends here too when its kerfur or its item is gone.
std::optional<Give> TakeReady();

// HOST: whether the item `propEid` still waits for the data its author sends after it. The command waits with it.
bool StillAwaited(uint32_t propEid);

// HOST: `slot` gives the item `propEid` to `kerfur`, or with 0 takes what it holds into its own hand. The refusal to
// answer with, or none. The caller has judged the kerfur, its job and the sender's reach to it.
std::optional<coop::net::kerfur_command_answer::KerfurRefusal> HostRun(coop::net::Session& session, void* kerfur,
                                                                       uint8_t slot, uint32_t propEid);

// The world changes or the session ends: the pending give is dropped and its item lies where it fell.
void Forget();

}  // namespace coop::kerfur_command_take
