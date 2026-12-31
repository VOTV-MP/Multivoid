// coop/dev/rpg_hardening_drill.h -- the RPG lane's fault drill ([dev] rpg_hardening_drill, a comma list of arms run in
// order on the peer they belong to). Each arm stages one fault on the real path and reads what the lane did; its red
// (rpg_hardening_red) switches off the guard of the arm that is running, inside the guard. The Fail* hooks fire only for
// the fault the running arm armed, once each. Game thread.
//
// The host says the one verdict `rig: VERDICT rpg-hardening`; the guest sends it each of its arms' results as they fall.
// Without the red: PASS "every arm passed (N)" once every listed arm has, else the first that did not ends it, FAIL "arm <a>
// failed" or INVALID "arm <a> could not be measured". With the red every arm must fail: FAIL "every arm failed (N)", else
// INVALID "arm <a> passed under the red" or "could not be measured". INVALID "arms still owed after 180 s: <a>,<b>" is
// counted from the host's own last arm; before it, a guest not world-ready for 60 s once the arms began is INVALID too.

#pragma once

#include <cstdint>

namespace coop::net { class Session; }

namespace coop::dev::rpg_hardening_drill {

enum class Fault : uint8_t {
    Off, RegistryCapacity, CopyCapacity, ReplayOrder, Recovery, CopyFlags, Backoff, AimDirty, AimFlags, Rotation,
    Malformed, Envelope, PoseStep, LaserReach, Occupant,
};

enum class Verdict : uint8_t { Pass, Fail, Invalid, Pending, Staged };

// The red of `fault` is on and that arm is running now.
bool Red(Fault fault);
// The staged faults: a spawn, a move, an aim write or a rotation read that the running arm makes fail.
bool FailSpawn(uint16_t seq);
bool FailMove(uint16_t seq);
bool FailAimWrite();
bool FailRotationRead();
// HOST: the laser bound judged a slot's claimed point (rpg_sync's JudgeAndRelay), while laser_reach runs.
void OnLaserJudged(int slot, const float (&laser)[3], bool accepted);
void Tick(net::Session& session);

}  // namespace coop::dev::rpg_hardening_drill

namespace coop::net {
dev::rpg_hardening_drill::Verdict CheckRpgPacketForDrill();
// The malformed arm's red: the receive check takes any rotation (net cannot read the drill's rows).
void SetRpgRotationCheckOffForDrill(bool on);
}
