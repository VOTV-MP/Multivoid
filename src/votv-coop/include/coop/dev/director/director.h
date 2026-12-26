// coop/dev/director/director.h -- the autonomous bot-director BRAIN, a Baritone analogue.
//
// The brain is the architectural half of Baritone that ports; the voxel pathfinder is replaced
// by the engine's baked NavMesh. Minimal but real: a read-model (PlayerContext, for Baritone's
// IPlayerContext), priority-arbitrated processes (IProcess, for IBaritoneProcess) driven by a
// tick loop (ControlManager, for PathingControlManager). Concrete behaviours plug in as
// processes, and arbitration is EMERGENT from context -- a full hand activates ClearHand,
// which preempts Goto -- rather than a hardcoded step sequence. That is what makes the bot
// state-aware: it reads its OWN state and reacts instead of pushing input blindly.
//
// DEV-ONLY (rule 3): the director exercises the game for autonomous testing and is not in the
// shipping gameplay path. It drives the game ONLY at the human-input seam (AddMovementInput,
// the input-action events, forced aim), so the bot is authority-equivalent to a human client.
// All engine access is on the game thread.

#pragma once

#include "ue_wrap/core/types.h"

#include <windows.h>   // DWORD/WINAPI/LPVOID for the worker-thread entry

#include <atomic>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace coop::director {

// The forced aim from `from` to `to`: the yaw and pitch that point there, no roll. For a drill that
// turns the camera until the game's interaction trace strikes what it wants.
ue_wrap::FRotator LookAt(const ue_wrap::FVector& from, const ue_wrap::FVector& to);

// The read-model (Baritone IPlayerContext analog): the bot's view of its OWN state,
// refreshed each tick on the game thread. A process reads this, never the engine directly.
struct PlayerContext {
    void*             player    = nullptr;   // possessed local mainPlayer_C (GetController()!=null)
    bool              possessed = false;
    ue_wrap::FVector  pos{};
    void*             held      = nullptr;   // grabbing_actor (PHC-held prop) => a full hand
    void*             holding   = nullptr;   // holding_actor (chipPile/clump morph carry)
    bool              placeMode = false;     // drop_place (R-hold placement mode)
    bool              posUnread = false;     // possessed, but its location read failed

    bool HandFull() const { return held != nullptr || holding != nullptr || placeMode; }

    // Populate from the live engine state. Game thread only. False if no possessed player, or if
    // its location could not be read (posUnread).
    bool Refresh();
};

// The shared goal the process set reads + writes (the Blackboard). Set by the scenario.
struct DirectorGoal {
    void*             targetActor = nullptr;  // e.g. the chosen chipPile
    ue_wrap::FVector  targetPos{};
    float             reachCm     = 170.f;    // the interaction verb's OWN reach, not a nav constant
    bool              grabbed     = false;    // set by GrabProcess on success -> terminates the run
    bool              reached     = false;    // set by ReachProcess (walk-to, no grab) -> terminates the run
    // Walk the straight line instead of a NavMesh route: a target in plain view through an opening
    // the baked NavMesh does not know is open, as a door's doorway once the door has swung open.
    bool              straight    = false;
    // A drill whose verdict IS the walk or its route sets this: the stage (stage.h) leaves the walker where it
    // stands for this walk, however far the goal.
    bool              walkFromHere = false;
    bool              keepHand    = false;    // the walk leaves what the hand holds: ClearHand stands by
    bool              staged      = false;    // the stage has run for this goal: Run's own call is then a no-op
    bool              failed      = false;    // set by any process on a hard failure
    const char*       failReason  = "";
    // The walks' epoch this walk belongs to: WalkEpoch() read on the game thread when its drill started
    // it, inside its session. A run whose epoch EndWalks has moved past fails at its next tick. Unset,
    // the run takes the epoch it starts in.
    std::optional<uint32_t> epoch;
    // Set by the owner of a background walk to end it at the run's next tick (CancelBackgroundWalk); the
    // flag lives in that walk. Unset for a run nobody cancels.
    const std::atomic<bool>* cancel = nullptr;
    // The route the Goto last walked, its start first, refilled on each path it takes: ground the
    // walker has crossed, for a scenario that needs a point it can surely stand on again.
    std::vector<ue_wrap::FVector> route;
    // What the logs say of this walk, set by the stage (stage.h) and read by the long-walk line (ControlManager::Run).
    std::string why;                 // the walk, named: "the walk to (x,y,z)"
    std::string stagedAt = "none";   // where the stage put the walker: "at the bed anchor", "beside slot 0", or none
    std::string stageNote;           // why the stage did not place the walker (or did not run)
};

enum class ProcStatus { Idle, Working, Done, Failed };

// A decision unit competing for control (Baritone IBaritoneProcess analog). Higher
// Priority wins; the highest-priority process whose IsActive(ctx) is true drives the tick.
// The object PERSISTS across ticks, so per-behaviour state (a computed path, a settle
// timer, a retry latch) lives in its members.
class IProcess {
public:
    virtual ~IProcess() = default;
    virtual const char* Name() const = 0;
    virtual int         Priority() const = 0;
    virtual bool        IsActive(const PlayerContext& ctx) const = 0;
    virtual ProcStatus  OnTick(const PlayerContext& ctx) = 0;   // does its work (drives input at the seam)
    // Control moved to another process, or the run ended (any way it ends): a key the process holds
    // down is let go here. Game thread.
    virtual void        OnLostControl() {}
};

// The priority-arbitrated tick loop (Baritone PathingControlManager analog). Each tick,
// on the game thread: refresh the context, pick the highest-priority ACTIVE process, run
// its OnTick. The worker thread only paces the loop + checks termination.
class ControlManager {
public:
    void Add(std::unique_ptr<IProcess> proc);
    // First the stage (stage.h): a walk that would cross the map starts at the anchor (a fixed spot, or a stand beside
    // another player) nearest its goal, and the deadline counts from there. Then drive until goal.grabbed / goal.reached / goal.failed /
    // the deadline, or until the walks' epoch moves past the goal's. Returns true iff the goal was grabbed or
    // reached.
    bool Run(DirectorGoal& goal, int maxSeconds);
private:
    bool Drive(DirectorGoal& goal, int maxSeconds);   // Run's loop; Run then lets the last driver go

    std::vector<std::unique_ptr<IProcess>> procs_;
    IProcess* inControl_ = nullptr;
    float walkedCm_ = 0.f;   // the ground Drive's walker covered, flat; a jump (a teleport) is no walking
    float walkedS_ = 0.f;    // and the wall seconds it took
};

// The walks' epoch, and its end: EndWalks fails every run in flight at its next tick, and every run whose
// goal carries an earlier epoch. A walk belongs to the session its drill runs in, and the pawn it drives
// outlives that session, so the session's end calls it. Any thread.
uint32_t WalkEpoch();
void EndWalks();

// Build the walked-grab process set for `goal` and add it to `mgr`
// (ClearHand prio 100 > Goto prio 50 > Grab prio 40). In proc_walkgrab.cpp.
void AddWalkGrabProcesses(ControlManager& mgr, DirectorGoal& goal);

// Build the walk-TO process set (no grab): ClearHand prio 100 > Goto prio 50 > Reach prio 40.
// Reach sets goal.reached (terminating the run) after a brief settle once within goal.reachCm.
// Used by scenarios that walk to a target and then do their OWN interaction (the container
// probe). In proc_walkgrab.cpp.
void AddWalkToProcesses(ControlManager& mgr, DirectorGoal& goal);

// The walk-TO set without ClearHand: Goto prio 50 > Reach prio 40, for a walk that carries what the
// hand holds -- ClearHand would drop it at the first tick, since a full hand out of reach is
// exactly its trigger. In proc_walkgrab.cpp.
void AddCarryToProcesses(ControlManager& mgr, DirectorGoal& goal);

// Pick the chipPile a walking player can actually get to: among the live piles `minCm`..`maxCm`
// from `player`, the one with the SHORTEST NavMesh route whose last point lies within grab distance
// of the pile (a pile on a shelf or behind a wall has a route that ends short or winds far around).
// Fills goal.targetActor / goal.targetPos; false when the save has no such pile. Every drill that
// needs a player AT a pile uses this and then walks -- none computes a standoff and teleports to
// it: a computed point can sit inside geometry, and the game's anti-noclip then takes the player
// out of the world. With `awayFrom`, a pile closer than `awayMinCm` to it, measured flat, is refused:
// a drill that needs its walker apart from another body. Game thread.
bool PickReachablePile(void* player, float minCm, float maxCm, DirectorGoal& goal,
                       const ue_wrap::FVector* awayFrom = nullptr, float awayMinCm = 0.f);

// True iff the last run's ClearHand had to use the effect-seam release because the input-seam
// drop was MEASURED inert -- i.e. the drop was NOT input-seam-faithful (surfaced in the verdict).
bool DidClearHandUseEffectFallback();

// A walk-to run on a worker thread, for a drill that polls it from its game-thread tick instead of
// blocking the thread the run drives: the walk-to set, or with `carry` the carry-to set, which keeps what
// the hand holds. Started on the game thread in the drill's session, the goal takes that session's walk
// epoch, so the walk ends with the session. `state` is 0 while it walks, 1 once it reached `to` within
// `reachCm`, 2 when it failed, ran out of `deadlineS` or did not start. In background_walk.cpp.
struct BackgroundWalk {
    DirectorGoal     goal;
    bool             carry = false;
    std::atomic<int> state{0};
    std::atomic<bool> cancelled{false};
};
// `through`, when given, is the prop the walk is about (a goal's own target): a walk stopped by it does not delete it, as the
// blocker delete leaves a goal's own target (blocker_delete.h). `straight` walks the line to `to` through the input seam with
// no NavMesh route and no stage (DirectorGoal::straight): a short step onto a surface the NavMesh does not cover.
// `walkFromHere` leaves the walker where it stands, however far `to` is (DirectorGoal::walkFromHere).
std::shared_ptr<BackgroundWalk> StartBackgroundWalk(const ue_wrap::FVector& to, float reachCm, int deadlineS,
                                                    bool carry = false, void* through = nullptr, bool straight = false,
                                                    bool walkFromHere = false);

// End a background walk at its next tick: the worker lets go of the keys it holds and `state` reads 2.
// For a drill that failed while its walker was still walking. Any thread.
void CancelBackgroundWalk(BackgroundWalk& walk);

// The scenario entry (director_run.cpp): resolve the player, pick an OPEN chipPile via the
// NavMesh, run the brain to grab it. Env-gated (VOTVCOOP_RUN_DIRECTOR_WALKGRAB=1).
void RunWalkGrabDirector();

// Worker-thread wrapper for the harness dispatch. Pass to ::CreateThread / SpawnIf.
DWORD WINAPI WalkGrabDirectorThread(LPVOID arg);

// The container-take INPUT PROBE (container_take_probe.cpp): resolve a placed, non-empty,
// nav-reachable world container, walk to it (the brain), then drive the FAITHFUL human take
// chain (openContainer -> slot pressButton -> em_take) and MEASURE whether the take executed
// (the container's GObjStack item count decremented). extract(Index) is a NON-FAITHFUL
// diagnostic fallback. Records the container's baked FName + a positive/negative control.
// A HALT-style drivability probe: its verdict decides whether the container concurrent-take
// race is buildable on the reflected-verb model. Env-gated (VOTVCOOP_RUN_CTAKE_PROBE=1), solo.
void RunContainerTakeProbe();
DWORD WINAPI ContainerTakeProbeThread(LPVOID arg);

// The two-peer CONTAINER concurrent-take RACE (container_race.cpp), the director's reason for
// existing. Both peers walk to the SAME container (a deterministic shared target), open it,
// log ARRIVED, wait on an orchestrator GO sentinel -- a future-timestamp file, good for
// sub-millisecond simultaneity on one box -- then fire the faithful take (openContainer, then
// setHoverContainerSlot on the bound slot, then pressButton) at the same instant. Each peer
// counts X locally afterwards and the driver sums across peers: 1 is correct, 2 a duplicate, 0
// means X vanished, more is worse. Modes: "race" (both take) and "control" (only the host
// takes, whose solo sum must be 1 before the summation is trusted). The host picks the
// container and names it in a sentinel file beside the GO file; the client takes that one. Env:
// VOTVCOOP_RUN_CTAKE_RACE=1, VOTVCOOP_RACE_MODE, VOTVCOOP_RACE_ROLE, VOTVCOOP_RACE_GO_FILE.
// Greppable as "director/ctake-race:".
void RunContainerRace();
DWORD WINAPI ContainerRaceThread(LPVOID arg);

// The two-peer GRAB race (grab_race_probe.cpp), the measure of the one-holder rule: the host names a loose keyed
// prop in a peer_signal signal, both peers walk to it and aim, the host names a GO instant, then both run the grab
// chain at it; each watches the prop for a few seconds and logs who holds it and which slot drives its copy, and the
// host judges both and logs VERDICT PASS or FAIL. Modes: "race" (both fire) and "control" (the host alone). Env:
// VOTVCOOP_RUN_GRAB_RACE=1, VOTVCOOP_RACE_MODE, VOTVCOOP_CAN_DIR, optionally VOTVCOOP_RACE_THING=heavy|light (the host
// lays an order box or a roll of tape for the race) and VOTVCOOP_RACE_FIRE_DELAY_MS with
// VOTVCOOP_RACE_DELAY_ROLE (the peer it holds back); each peer's role is the session's. Greppable as "grab-race:".
void RunGrabRace();
DWORD WINAPI GrabRaceThread(LPVOID arg);

}  // namespace coop::director
