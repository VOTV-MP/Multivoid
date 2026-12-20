// coop/session/join_progress.h -- the client-side join lifecycle state machine, the logic
// layer behind the loading screen, and the owner of the notice the end-reason dialog (ui/end_reason_dialog) shows.
// This owns the join state (the phase, the stage inside the first phase, the counts, a host
// label); the loading screen only renders a snapshot of it. The drivers: the browser connect
// actions raise Connecting; the pump forwards the session's link stage each tick; the harness's
// transfer wait loop reports the download and then the world load; the event feed's snapshot
// begin, prop spawn and snapshot complete drive Receiving to hidden; the aggregate disconnect
// resets; a master, start or transport connect failure fails. Connecting is raised only by the
// browser connect actions, never by the env or script client boot, so the loading screen is
// browser-join only. The host never enters this (the connect is gated on the client role); it
// uses the game's own native load screen, the MTA shape of a status owner and a transfer box
// reading it. Four writer contexts: the bringup, net drain, timeline (the harness join loop) and
// render threads. The timeline thread's writes race the net thread's, so its transitions are
// compare-exchanges, never blind stores: a read-then-store could re-raise a cover a concurrent
// Reset had just taken down. Atomics plus a tiny mutex for the label and the notice; no engine calls.

#pragma once

#include "coop/net/end_reason.h"

#include <cstdint>
#include <string>

namespace coop::join_progress {

enum class Phase : int {
    Idle = 0,     // no join in progress -- the cover is hidden
    // The handshake, ICE and admission, indeterminate. Usually ends at the first download note,
    // but not always: an in-gameplay client join, a host with no save, and a host that never
    // sends a begin all go straight to the snapshot from here with no download phase.
    Connecting,
    // The host's world blob is streaming in, determinate in bytes. This phase exists because it is
    // the longest part of a real join and once rendered as a connecting marquee: the effective
    // send rate on any internet link is the transport's minimum rate (no bandwidth estimation),
    // so a large world is many seconds of a screen that said nothing was happening, next to a
    // cancel button, and field joiners quit within seconds of a working download.
    Downloading,
    // The blob is in and the engine is loading it. Indeterminate: nothing reports progress out of
    // the save load, and this stage is typically half a minute to a minute and two at the cap
    // (the pump's world-ready deadline), longer than the download. Without it the cover sat on a
    // determinate bar frozen at full under the download text for that whole window, a stronger
    // hung signal than the marquee this replaced; three names for four real stages produced
    // that, and the fourth name is the fix.
    LoadingWorld,
    // The world is up and this client has announced world-ready: everything from here is the
    // host's to send. A phase of its own because the wait has a different owner and a different
    // failure -- under LoadingWorld's label a joiner waiting on a host that deferred its bracket
    // read as "still loading" for four minutes, and the screen blamed the wrong side. An
    // in-gameplay join, which never downloads or loads anything, enters here directly.
    AwaitingWorldStream,
    Receiving,    // BeginSnapshot..Complete: streaming the world, determinate bar
};

// The stages inside Connecting, each with its own sentence on the screen. Six things happen
// before the first download byte, and under one label a joiner cannot tell a slow one from a
// stuck one. The link stages come from the session's own callback edges, forwarded by the pump;
// the last comes from the save transfer's state (requested, no begin yet).
enum class Stage : int {
    None = 0,
    FindingHost,      // the server list is being asked where the host is
    Dialing,          // the transport is connecting (a direct dial, or signaling)
    FindingRoute,     // ICE is looking for a path to the host
    ProvingIdentity,  // the socket is up; the identity exchange is running
    Joining,          // admitted; the seat and the roster are landing
    WaitingForWorld,  // the host is capturing its live world for the transfer
};

// An immutable copy for the renderer: one cheap struct, no locks held by the caller.
struct View {
    Phase    phase = Phase::Idle;
    Stage    stage = Stage::None;  // meaningful in Connecting only
    std::string host;       // label: "Connecting to <host>"
    uint32_t applied = 0;   // props applied so far (<= total)
    uint32_t total = 0;     // prop candidate total from SnapshotBegin (0 until Receiving)
    uint32_t doneBytes = 0;  // world blob received so far (0 outside Downloading)
    uint32_t totalBytes = 0; // world blob size from the Save stream's Begin (0 until it is admitted)
    uint64_t stageMs = 0;   // in the current phase, or stage while Connecting: the "still working"
    uint8_t  hostPhase = 0;  // the host's last beacon (net::HostJoinPhase); 0 = none heard yet
};

// What the end-reason dialog shows: the code, the site's own text beside it, and whether the
// join had completed when the link ended (the title says "Could not connect" or "Disconnected").
struct Notice {
    coop::net::EndReason code = coop::net::EndReason::None;
    std::string detail;
    bool afterJoin = false;
};

// Driven by the network layer, client only. `first` is the stage the action starts in: a
// browser join asks the server list first, a direct or identity dial goes straight to the transport.
void BeginConnect(const std::string& hostLabel, Stage first);  // -> Connecting
void BeginSnapshot(uint32_t propTotal);            // -> Receiving (determinate)

// The stage inside Connecting moved. Forwarded by the pump each tick from the session's link
// stage; idempotent on the same value, a no-op outside Connecting, so a late report cannot
// relabel a later phase.
void NoteStage(Stage stage);

// The world-blob download moved `doneBytes` of `totalBytes`. Pulled, not pushed: the harness's
// menu-mode join loop already spins waiting on the transfer, so it polls the transfer's
// progress and forwards it here; no per-chunk work is added to the net thread, and the
// receive path keeps its single writer. A positive total is what promotes Connecting to
// Downloading; a zero total (no begin yet, or a no-save host) leaves the phase alone, so the
// marquee still covers the pre-begin window. A no-op unless a client join is in flight.
void NoteDownload(uint32_t doneBytes, uint32_t totalBytes);

// The blob is complete and the engine is about to load it: the cover goes indeterminate again
// and says so. Called by the harness the moment its transfer wait loop exits successfully,
// before the blocking world load. A no-op unless a client join is in flight in a phase this
// can legally follow.
void BeginWorldLoad();

// WHY THIS CLIENT HAS NOT ANNOUNCED WORLD-READY YET. Between the engine reaching gameplay and
// the announce sit gates that are this machine's own, and six of the seven carry no deadline of
// their own: a local player that never resolves, three registry-coherence reads, the loaded world's
// save replay (its own wait is bounded only for a world change, and a watch that cannot see the
// replay ends the join by name), and the prop key index (which clears once it has seeded and the
// object index has no backlog, and ends the join, MV-J32, on an install that can never seed). The
// seventh, the load-tail quiescence probe, carries its own 120 s ceiling and always latches. Until B2
// the only thing standing behind any of them was the 240 s whole-join failsafe, which is deleted --
// so the pump names the gate it is blocked on, once a tick, and the phase waits on THAT changing. The
// same rule as the host's beacon, pointed at ourselves.
enum class WorldGate : uint8_t {
    None = 0,
    NoLocalPlayer,       // no possessed local player in a gameplay world yet
    RegistryUnseeded,    // the prop registry has never seeded
    RegistryOtherWorld,  // it is seeded, but for a world that is not the one we loaded
    RegistryPurging,     // it is draining a dead world
    SaveReplayPending,   // the loaded world's save replay has not returned yet
    WorldSettling,       // the load tail has not quiesced -- the gate with its own ceiling
    KeyIndexPending,     // the prop key index has not caught up with the loaded world
};

// The pump's per-tick report while the announce is pending. A gate that CHANGED is progress; the
// same gate again is not, and is not logged either. Client, game thread.
void NoteWorldReadyGate(WorldGate gate);

// The sentence a gate is named by, for a waiter outside a join (a re-announce after a world change).
const char* WorldGateText(WorldGate gate);

// This client announced world-ready: the wait is the host's from here (its bracket, deferred or
// streaming). Driven by the pump at the announce. Accepts LoadingWorld (a menu-mode join whose
// world just came up) and Connecting (an in-gameplay join, which never downloaded or loaded
// anything); a no-op in any other phase and outside a client join.
void NoteWorldReady();

// The host's once-a-second beacon for this joiner arrived: `phase` is a net::HostJoinPhase and
// `done`/`total` its numerator and denominator. Two things happen -- the phase is kept for the
// screen, and a phase change or a rise of `done` renews the current phase's wait, which is what
// lets a join wait on the host's own word instead of on a clock. An unknown phase value renews it
// once, as any change does; its repeats do not. From the event feed, game thread.
void NoteHostBeacon(uint8_t phase, uint32_t done, uint32_t total);

// The renewal rule of NoteHostBeacon as a pure test: `wasPhase`/`wasDone` are the previous beacon's
// (phase 0 = none heard yet), and a beacon renews the wait when its phase differs or its `done`
// strictly rose. Its own function so a selftest can run the rule without a join in flight.
bool BeaconRenews(uint8_t wasPhase, uint32_t wasDone, uint8_t phase, uint32_t done);

void NotePropApplied();                            // ++applied (clamped); no-op unless Receiving
void Complete();                                   // -> Idle (cover lifts)
void Reset();                                       // -> Idle (force hide: disconnect/shutdown/abort)

// Abort the in-flight join. Two sources, one harness reaction (end the session, hide the
// cover, put the player at the menu with the browser), drained through TakeAbortRequest on the
// harness thread, since the render and net threads must not stop the net session directly (that
// joins the net thread): RequestCancel is the loading screen's cancel button, and Fail is a join that could
// not be established (a master or HTTP failure, a synchronous start failure, a transport
// connect that never reached connected), its code and detail logged so they surface in the
// console. Both are no-ops unless a join is active, and idempotent.
void RequestCancel();
void Fail(coop::net::EndReason code, const std::string& detail);

// The pre-flight refusal, the version gate: surface the code in the end-reason dialog for a
// join rejected before the connect ever ran (no cover, no abort to drain, so unlike Fail there
// is no active gate). The lifecycle matches a fail reason: it lives until the player
// acknowledges the dialog or the next connect clears it.
void RefuseJoin(coop::net::EndReason code, const std::string& detail);

// A listener for the refusals Fail and RefuseJoin raise, called with the code from inside them BEFORE the notice is stashed,
// on whatever thread raised it (an event, not a peek at the notice). It returns true when it CONSUMES the refusal: no notice is
// stashed then and the end-reason dialog never shows, so the listener's owner answers the player another way. Fail asks only
// when no earlier notice stands. One listener; null removes it. It must be quick and must not call back into Fail or RefuseJoin.
using RefusalListener = bool (*)(coop::net::EndReason code);
void SetRefusalListener(RefusalListener listener);

// How a join ended, for a listener that answers the END and not the reason: Joined at Complete, Refused by Fail or
// RefuseJoin (with the refusal's code), LinkEnded by NoteDisconnect before the join completed (net_pump tells it before the
// Reset of the cover), Cancelled by the player's cancel and by a Reset of a cover that no other ending took down. Told after the refusal listener and after the notice is
// stashed, on whatever thread ended it; Fail and RequestCancel tell only the call that won the abort. One listener
// (session_manager's, which routes a code join's end to its observers); null removes it. It must be quick and must not
// call back into join_progress.
enum class Ending { Joined, Cancelled, Refused, LinkEnded };
using EndListener = void (*)(Ending how, coop::net::EndReason code);
void SetEndListener(EndListener listener);

// A link the host or the transport ended once the player had a world to leave (a kick, a ban,
// the host quitting, the connection lost): the same dialog. No gate, like RefuseJoin; the pump
// raises it on the aggregate-disconnect edge when the session captured a close reason, which a
// stop the player initiated never leaves. `afterJoin` says the join had completed: then the
// title is "Disconnected" and this replaces whatever was there; a link that ended while the join
// was still in flight (the world loading or being received) fails the join instead, COULD NOT
// CONNECT with the first notice of the attempt standing, the way Fail keeps it.
void NoteDisconnect(coop::net::EndReason code, const std::string& detail, bool afterJoin);
bool TakeAbortRequest();  // true once if an abort (cancel OR fail) is pending, then clears

// The notice for the end-reason dialog. Fail stashes it only when it wins the abort (a racing
// cancel that won first blocks it) and only when not shutting down; a cancel clears it
// silently. Separate from the abort flag drained by TakeAbortRequest: the notice lives until
// the player acknowledges the dialog or a new connect clears it, so the harness's stop and
// reset in the abort drain does not wipe it. The notice listener below announces its changes; the OK
// button clears it.
bool NoticePending();            // lock-free: is a notice pending?
bool PeekNotice(Notice& out);    // true + copies iff a notice is pending (takes the mutex)
void ClearNotice();              // acknowledge (hide the dialog)

// A listener told after the notice appeared, was replaced or was cleared (an event: the dialog's owner opens or closes its
// surface on it, no peek per frame). Called outside the notice mutex, on whatever thread changed the notice; it must be quick,
// must not call back into this file's writers, and hands the work to its own thread. One listener; null removes it.
using NoticeListener = void (*)();
void SetNoticeListener(NoticeListener listener);

// Read by the renderer, and by the pump for the stage forwarding.
bool Active();        // phase != Idle (the cover should be drawn)
Phase CurrentPhase(); // one atomic load; stages are forwarded only while Connecting
const char* PhaseName(Phase p);  // the phase's name in the log vocabulary ("Receiving")
View Snapshot();      // thread-safe copy of the current state

// The phase watchdogs. There is nothing behind them.
//
// Each phase waits on a TOKEN that must keep advancing -- a byte of the download, a prop of the
// bracket, the host's beacon moving its numerator, or this machine's own announce gate changing --
// and fails with a reason naming that phase when it stops. Phases whose legitimate durations are
// independent and additive cannot share one budget: the failsafe that used to sit behind these
// spanned the dial, the host's capture, the download, the engine's world load and the bracket, so
// all it could ever say was that the sum ran long, which is the guess the field dialog was
// printing. It is deleted, and no phase inherited its job.
//
// Driven from harness::pump::TickWatchdogs, i.e. from the TimelineThread loops that drive the join
// itself -- NOT from the render. An overlay that fails to install is non-fatal and the game boots
// on without it, and a watchdog reachable only through the Present hook is dead for that whole
// session. Cheap and idempotent; call it as often as you like.
void MaybeTimeout();

}  // namespace coop::join_progress
