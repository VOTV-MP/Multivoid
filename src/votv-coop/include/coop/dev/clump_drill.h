// coop/dev/clump_drill.h -- [dev] the clump birth drill: a garbage clump the game births of no pile has its id in its birth
// frame and rolls on every peer. Ini clump_drill=rain_roll|mid_join, both peers, with flesh_rain_now on the host (the rain
// is coop/dev/clump_probe_rain's). Game thread; plain statics. The CLIENT judges, from what it sees itself (its mirror's roll poses and its places), and says
// `rig: VERDICT clump_<arm> PASS|FAIL|INVALID` -- a FAIL where it is decided, and nothing after it runs.
//   A rain clump (chip type 5) whose host move to its ToPile is at least 250 cm is JUDGED; it is FROZEN when its mirror took no
//   roll pose before the ToPile. A flesh pile that arrives by a PropSpawn after the rain began is the census route. A birth
//   row the host closed by the rest rule is judged by its mark: the mirror must stand within 100 cm of the host's place (a
//   mark whose clump the client never made is a FAIL, and one whose clump landed as a pile since is information).
//   The red differs in LATENCY: the host times a clump's finish to its NoteBorn and marks `clump_lag <median> <p90> <n>` at
//   the 20th; a median over 250 ms is a FAIL, and a DONE with no mark read is INVALID. rain_roll: PASS at the rain's end
//   with 20 judged and the lag in bounds. mid_join: the clumps a join snapshot materialises are judged, PASS at 5.
// The HOST marks the rain's start and end, its first five rest closes and (mid_join) ten birth rows opened since the rain through
// the probe store (harness/autotest/peer_signal); the client says `clump_drill: rain judged-ready` for that last mark in its
// own log, where the rig reads --rejoin-marker. The host says once a second while birth rows are open what the tick cost.
// Reds: clump_birth_off (no birth) for rain_roll, clump_snapshot_gen_off (no snapshot generation) for mid_join: FAIL.

#pragma once

#include <cstdint>

namespace coop::net { class Session; }

namespace coop::dev::clump_drill {

// Per session: the verdict tag's folder and, on the host, the rest observer. A latched read when the drill is off.
void Install(coop::net::Session& session);

// Once per pump tick, both roles: the host's ready line, the client's marks. A latched read when off.
void Tick(coop::net::Session& session);

void OnDisconnect();

// CLIENT, trash_mirror::Materialize: a trash mirror was stood up. `convert` is true for the convert path's re-skin, which the
// drill ignores; `x y z` is the host's place it was made at.
void OnMaterialised(uint32_t eid, uint8_t chipType, bool isClump, bool convert, float x, float y, float z);

// CLIENT, the roll pose apply site: a pose for `eid` drove its mirror.
void OnRollPose(uint32_t eid);

// CLIENT, before a PropConvert is applied: `x y z` is the converted form's place. A ToPile judges the clump.
void OnConvert(uint32_t eid, uint8_t kind, float x, float y, float z);

// HOST, the rain knob: the event was spawned / its watch ended.
void OnRainSpawned();
void OnRainDone();

// HOST: times the trash tick around it (TickCarry and the roll). A latched read when the drill is off.
class CostScope {
public:
    CostScope();
    ~CostScope();
    CostScope(const CostScope&) = delete;
    CostScope& operator=(const CostScope&) = delete;
private:
    int64_t t0_ = 0;
};

}  // namespace coop::dev::clump_drill
