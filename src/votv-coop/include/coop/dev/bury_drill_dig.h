// coop/dev/bury_drill_dig.h -- the holes' half of the bury drill (coop/dev/bury_drill): the dig_reveal arm and the join arm's holes.
//
//   dig_reveal  the CLIENT digs on a host mound the game's own way: its director walks it to a mound of the host's, a shovel comes into
//               its hand, its camera is turned until its own look trace is on the ground, and the shovel's own use swings. The dig is
//               asked of the host, which makes the hole and reveals. The client says the verdict when the three effects have applied:
//               the host's HoleBorn (a copy of the hole beside the mound), the mound's end, and the loot prop's bind (a prop copy of
//               the host's near the mound). Red bury_client_choke_off: the client's own hole reveals here, and the client says FAIL at
//               the first prop a census finds that was born here after the hole's BeginPlay and was not one the host sent (the local
//               loot); a reveal that mints none within its wait is INVALID. The host's refusal of the dig is INVALID at its answer, with
//               its reason. A swing that lands off the mound is INVALID.
//   join        (the holes' half) the host digs one hole itself, with the game's own spawn, once its hole watch is live and before the
//               client joins; at the client's hole
//               drain-done it reports how many holes it holds and a digest of their ids and places; the HOST compares them with what its
//               drain owed at its start. Red bury_hole_drain_off: one hole is not sent.
// Game thread.

#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace coop::dev::bury_drill_dig {

// The peer-signal mark the client's hole report is left in.
inline constexpr const char* kHoleReport = "bury_hole_report";

// ---- dig_reveal (CLIENT) ----

// The client applied the host's mound drain-done, a mound row bound or spawned a copy (its id and actor), a mound ended, a prop copy of
// the host's bound: the lane's own events, forwarded by the bury drill's hooks.
void OnClientDrainDone();
void OnClientRow(uint32_t id, void* actor);
void OnClientGone(uint32_t id);

// Every net-pump tick on the client with the arm on. `measure`: the throw_measure and swing_pile arms, whose swing this is: the swing is armed
// by coop/dev/bury_drill_throw before it (the dig swing throws) and read by it while it waits, and this arm says no verdict of its own.
void TickClient(uint64_t nowMs, bool measure);

// The shovel's own use, as the use key runs it (the hand's playerHandUse_RMB with `me` as the player): false when it does not resolve or
// the call is refused. The dig arm swings with it, and so does the shovel_fill arm (coop/dev/bury_drill_use). Game thread.
bool SwingShovel(void* me);

// ---- join, the holes' half ----

// HOST: one hole made by the game's own spawn, once, before any client joins; whether it was.
void StageHostHole();
bool HostHoleStaged();

// HOST: just before the hole drain-done of `slot`, the ids the drain owes it. CLIENT: the hole drain-done applied: its report is left.
void OnHostHoleDrain(int slot, const std::vector<uint32_t>& owed);
void OnClientHoleDrainDone(uint32_t rows);

enum class HoleVerdict { Pass, Fail, Invalid };
// HOST: the client's report judged against what the drain owed; `why` says it.
HoleVerdict JudgeHoles(const std::string& report, char* why, size_t cap);

// The session ended: both halves start over.
void OnDisconnect();

}  // namespace coop::dev::bury_drill_dig
