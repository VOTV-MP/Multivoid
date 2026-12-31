// coop/shots/shot_counters.h -- what this process's shots lane has counted since the session began, for the drills and the
// lane's own end-of-session lines. The host's half counts the reports it judged and refused, each refusal under its reason;
// the client's half counts what its outbox sent and dropped and the fire bodies that lost their post. Reasons are the lane's
// own static strings, matched by their text. Game thread.

#pragma once

#include <cstddef>
#include <cstdint>

namespace coop::shots {

// A row's wire id indexes judgedBy; the ids of the table stay below this.
inline constexpr size_t kRowIdSpace = 32;

// The table's size: kReasonCap - 1 distinct refusal reasons, each in its slot for the session, and the last slot is "other",
// where every reason past them is counted.
inline constexpr size_t kReasonCap = 40;

struct ReasonCount {
    const char* why = nullptr;  // a static string
    uint64_t    n   = 0;
};

struct LaneCounters {
    // HOST: reports the judge passed (in all, and by the row each named), ShotReport and ShotHit messages refused at the
    // receive boundary or by the judge (each counted once, under its reason), the times a head waited for a hand state the
    // hand lane still owed (a head that waits again counts again), the times a blast ask waited behind its shot's report
    // still queued (counted again each time it waits), ring entries pushed out by the cap, ring entries that reached the
    // end of their life (each counted once), and the RETIRE messages of sticky bombs that died without a blast: taken, and
    // those that named an unknown or already spent shot.
    uint64_t    judged = 0;
    uint64_t    judgedBy[kRowIdSpace] = {};
    uint64_t    refused = 0;
    uint64_t    rpgEnvelopeRefused = 0;  // distinct rockets, not refused reports or individual poses
    uint64_t    rpgStepRefused = 0;      // distinct rockets whose pose leapt from the last one taken
    uint64_t    rpgLaserRefused = 0;     // laser points past the look trace's reach or off the aim, each pose
    uint64_t    registryRefused = 0;     // EVERY PEER: own shot actors the full registry could not track
    ReasonCount reasons[kReasonCap] = {};
    size_t      nReasons = 0;
    uint64_t    waited = 0;
    uint64_t    waitedOnShot = 0;
    uint64_t    ringEvicted = 0;
    uint64_t    ringExpired = 0;
    uint64_t    retired = 0;
    uint64_t    retireNoop = 0;
    // HOST: hit entries the judge applied, and those it refused (each counted once, under its reason, in a table of its
    // own: an entry is judged against a shot the report's checks already passed or refused).
    uint64_t    entriesApplied = 0;
    uint64_t    entriesRefused = 0;
    ReasonCount entryReasons[kReasonCap] = {};
    size_t      nEntryReasons = 0;
    // CLIENT: reports, hit messages and RETIRE messages sent, messages dropped unsent (a report the hand never announced,
    // a full queue, a send the session refused), and fire bodies that began and never ended.
    uint64_t    reportsSent = 0;
    uint64_t    hitMsgsSent = 0;
    uint64_t    retiresSent = 0;
    uint64_t    dropped = 0;
    uint64_t    orphaned = 0;
    // HOST: shots cued (a cue reached a watcher or the host played it itself), the ShotCue messages sent in all, and the
    // SPENT ones among them; the host's own SPENT is told by its rocket's birth seam or, failing that, its registry entry.
    uint64_t    cuesSent = 0;
    uint64_t    cueMsgs = 0;
    uint64_t    spentMsgs = 0;
    // EVERY PEER THAT SHOWS A SHOT (a client for a cue it received, the host for a client's shot it plays itself): show
    // copies spawned, show copies that ended (SPENT, life, silence, evicted or gone), show copies whose own Blueprint ticked (the
    // kinematic red's evidence, counted only while that red is on), cues of a hitscan shot with no mirror to play on, and
    // the sounds the mirror's own audio set could not play, show copies destroyed at once because their tick, physics or
    // collision would not turn off, show copies that could not be made at all (no class here, a spawn that returned nothing,
    // a spawn that did not finish, one that would not turn off, or the display full of flying rockets: each of them counted
    // once), SPENT cues that reached a watcher after their copy ended on its own within the last 10 s (impact, life,
    // silence, evicted: not a refusal, only counted), and SPENT cues of a shot that never had a copy (the sticky bomb's): counted,
    // no refusal either.
    uint64_t    showsSpawned = 0;
    uint64_t    showsEnded = 0;
    uint64_t    showTicked = 0;
    uint64_t    showNoMirror = 0;
    uint64_t    showNoSound = 0;
    uint64_t    showUnsafe = 0;
    uint64_t    showFailed = 0;
    uint64_t    spentLate = 0;
    uint64_t    spentNoCopy = 0;
    // HOSTED ROWS (shot_hosted.h). HOST: the shots the host made from a judged report, and the props its sonic blasts
    // pushed. CLIENT: bodies cancelled at their PRE, shot actors held until the confirm and dissolved, the overlaps a reach body's blast
    // had refused, and what the reds let through: a cancel body run here, a hosted shot actor made here, a reach body's
    // overlap run here.
    uint64_t    hostedMade = 0;
    uint64_t    hostedEnrolled = 0;   // of those, the actors the world-actor lane holds (its allowlist names their class)
    uint64_t    hostedPushed = 0;
    uint64_t    hostedCancelled = 0;
    uint64_t    hostedDissolved = 0;
    uint64_t    hostedReachCut = 0;
    uint64_t    hostedOwnRan = 0;
    uint64_t    hostedOwnMade = 0;
    uint64_t    hostedReachRan = 0;
    // A dissolve row's confirm: sent by the host to the shooter with the judged cue, taken by the shooter (its held local body
    // dissolved), and the red's early dissolve (a local body dissolved at its birth, before any confirm).
    uint64_t    hostedConfirmsSent = 0;
    uint64_t    hostedConfirmsTaken = 0;
    uint64_t    hostedDissolvedEarly = 0;
    // A dissolve row's held local bodies: held, finished and prepared, hidden, with the tick off, their own ticks refused, and
    // the ones destroyed at the row's lifetime bound for want of a confirm (the confirmed are hostedDissolved).
    uint64_t    hostedHeld = 0;
    uint64_t    hostedHeldPrepared = 0;
    uint64_t    hostedHeldHidden = 0;
    uint64_t    hostedHeldTickOff = 0;
    uint64_t    hostedHeldTicked = 0;
    uint64_t    hostedHeldExpired = 0;
    uint64_t    hostedCapRefused = 0;   // a hosted shot refused for want of room in its slot's live actors
    // EFFECT ROWS (shot_effect.h). HOST: effects made (in all, and by row), traces that hit nothing, hits the row's gate took
    // (a cook of what is no food, a body that does not simulate, a component already there), and the red's skipped effects.
    // CLIENT: effects refused by what the call meant (in all, and by row), template names that did not resolve, windows whose
    // body ended without its post and were closed by the tick, and what the red let through (a refused effect that ran).
    uint64_t    effectApplied = 0;
    uint64_t    effectAppliedBy[kRowIdSpace] = {};
    uint64_t    effectNoTarget = 0;
    uint64_t    effectGated = 0;
    uint64_t    effectApplyOff = 0;
    uint64_t    effectRefused = 0;
    uint64_t    effectRefusedBy[kRowIdSpace] = {};
    uint64_t    effectUnresolved = 0;
    uint64_t    effectScopeLeaked = 0;
    uint64_t    effectRefuseRan = 0;
    // The reasons an effect was neither made nor refused as asked. CLIENT: effects held back without a report to the host (the host
    // could not judge yet, its view unread, not every effect hook live: refused all the same), uses CANCELLED at the fire body because
    // the hook that refuses their effect was not live (effectUnheld), item classes that did not resolve, windows past the stack's
    // depth. HOST: hits whose component presence the engine could not answer (never counted as gated), and a made effect whose
    // `force` write failed (effectForceFailed: the component stands and the effect counts as made).
    uint64_t    effectHeld = 0;
    uint64_t    effectUnheld = 0;
    uint64_t    effectClassUnresolved = 0;
    uint64_t    effectWindowOverflow = 0;
    uint64_t    effectUnknown = 0;
    uint64_t    effectForceFailed = 0;
    // The look of an effect (ShotEffect). HOST: looks sent (one per peer told), and effects made on a prop that has no element id
    // to name or whose own shot's origin was not read. CLIENT: looks taken (added to the copy), and looks dropped for a reason the
    // receiver counts (a target not here, of another class, or already carrying the look): a drop is no refusal of the message and is
    // not counted in `refused`.
    uint64_t    effectLookSent = 0;
    uint64_t    effectLookNoTarget = 0;
    uint64_t    effectLookTaken = 0;
    uint64_t    effectLookDropped = 0;
    const char* effectLookDropWhy = nullptr;   // the latest drop's reason (a static string), for a drill to read; null before the first
    // The same peers: hitscan cues played on a shooter's mirror and, of those, the ones whose muzzle flash played; and the
    // class of the latest show copy spawned and why the latest one ended (static strings, null before the first), for a
    // drill to read.
    uint64_t       showCosmetic = 0;
    uint64_t       showMuzzle = 0;
    // The kavotia's and the Igetis's beam drawn (shot_show::PlayBeam): a client shooter's on its own gun, whose fire body was
    // cancelled, and a watcher's on the shooter's hand mirror.
    uint64_t       beamsOwn = 0;
    uint64_t       beamsMirror = 0;
    const wchar_t* lastShowClass = nullptr;
    const char*    lastEndWhy = nullptr;
};

LaneCounters GetCounters();

// How many messages were refused for `why`, compared by text; 0 for a reason never seen.
uint64_t RefusedFor(const LaneCounters& c, const char* why);

// How many hit entries were refused for `why`, compared by text; 0 for a reason never seen.
uint64_t EntryRefusedFor(const LaneCounters& c, const char* why);

namespace detail {

// The writable counters, for the lane's own files.
LaneCounters& MutCounters();

// One message refused for `why`.
void NoteRefusal(const char* why);

// One hit entry refused for `why`.
void NoteEntryRefusal(const char* why);

// Forget everything, at the session's end.
void ResetCounters();

}  // namespace detail

}  // namespace coop::shots
