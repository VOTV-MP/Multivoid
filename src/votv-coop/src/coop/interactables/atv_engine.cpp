// coop/interactables/atv_engine.cpp -- the engine's sound on an ATV's copy while another peer drives it. The game switches the
// engine's sound only in its own sit, its own dismount and the driver's keys, so only the driver would hear it. A copy
// nobody here sits in follows the seat table and the stream instead: the seat's announced change starts or stops the engine,
// the game's own dismount (the yield of a seat this peer lost) settles it again, and the driver's throttle (the stream's
// driveBits) and the copy's brake steer its drive sound. Only the SOUND side runs (ue_wrap/devices/atv.h says why: the
// game's own sound_drive also writes isDrive, which burns fuel and drains the battery). Game thread only.

#include "coop/interactables/atv_sync_internal.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/interactables/atv_drill_events.h"
#include "coop/interactables/atv_seat_table.h"
#include "coop/net/protocol.h"
#include "coop/player/players_registry.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/devices/atv.h"
#include "ue_wrap/facts/function_row.h"

#include <cstring>

namespace coop::atv_sync {
namespace {

namespace A  = ue_wrap::atv;
namespace R  = ue_wrap::reflection;
namespace sg = ue_wrap::script_gate;
namespace DE = coop::atv_drill_events;

// The game's dismount of the local player's seat, which switches every engine sound off (ATV.cpp:584-644) and runs from the
// yield of a seat the host gave another peer (atv_body.cpp YieldSeat), the leave key (:1977) and a faint (fainted, :5427).
UE_FACT_FN(kRowDismount, "atv_engine", L"ATV_C", L"dismount", Declared);
constexpr int kTag = 0x41454E47;   // 'AENG'

bool g_watchRegistered = false;
bool g_watchSettled = false;
bool g_dismountOfLocal = false;    // the PRE's read for its POST (the body does not re-enter itself)

// The one rule: this peer's copy sounds the engine while the table names another peer in the driver's seat and this peer's
// own player is not in it. The seat names this peer for a moment after its own dismount, and the game's own sit and
// dismount run this peer's own sound, so a seat that is this peer's is never sounded here.
bool EngineWanted(uint8_t occupant, uint8_t localSlot, bool localSeated) {
    return occupant != 0xFF && occupant != localSlot && !localSeated;
}

// The drill's reds (dev, default off), each read once.
bool RedSoundOff() {
    static const bool v = coop::config::ResolveFlag(coop::config_registry::rows::atv_engine_sound_off);
    return v;
}
bool RedThrottleOff() {
    static const bool v = coop::config::ResolveFlag(coop::config_registry::rows::atv_engine_throttle_off);
    return v;
}
bool RedStopOff() {
    static const bool v = coop::config::ResolveFlag(coop::config_registry::rows::atv_engine_stop_off);
    return v;
}

bool RedAdoptCue() {
    static const bool v = coop::config::ResolveFlag(coop::config_registry::rows::atv_engine_adopt_cue);
    return v;
}

// Settles the copy's engine against the table, the local slot and the engine's own seat fields, read now. Called at each event
// that can change what the table and the game's own sound say: a seat change (OnSeatEngine), and the end of the game's own
// dismount of this peer's player (OnDismountPost, `gameSwitchedOff`: the game has just stopped every sound this copy made, ours
// included, so what this peer shows is nothing, whatever the entry last held). `withCue` is false for a start of an engine
// that was already running (a seat adopted from a snapshot, the seat restored after the game's dismount): a cue announces a start.
// A seat change and the game's dismount are two events: a sit, its yield and the leave inside one frame lets the sit's delayed
// start (:761) run after the dismount's POST, so the loop may sound with nothing shown until the table's next change (accepted).
void SettleEngine(AtvEntry& e, bool withCue, bool gameSwitchedOff) {
    if (!R::IsLiveByIndex(e.actor, e.idx)) return;   // an entry ending with its actor
    if (gameSwitchedOff) {
        e.engineShown = false;
        e.driveSounding = false;
    }
    auto& reg = coop::players::Registry::Get();
    const bool want = EngineWanted(e.seatOccupant, reg.LocalPeerId(), IsLocalOccupant(e.actor, reg.Local()));
    if (want == e.engineShown) return;
    if (want) {
        if (RedSoundOff()) return;
        bool anyOn = false;
        const bool ok = A::EngineStart(e.actor, withCue, anyOn);
        if (ok || anyOn) e.engineShown = true;   // a start that failed part way left a component on: its stop must run
        if (ok) SteerDriveSound(e);   // a throttle already taken (the joiner's adopt block, a late seat) sounds at once
        // The game's dismount ended with its stop cue (ATV.cpp:637-643), which a copy whose engine goes on must not blip.
        if (gameSwitchedOff) A::EngineStopCueOff(e.actor);
        if (DE::On()) DE::Note(DE::kEngine, 0, ok ? 1 : 0, withCue ? 1 : 0, 0.f, 0.f, 0.f, DE::KeyTag(e.key));
        UE_LOGI("atv_engine: the engine of the ATV driven by slot %u started on this peer's copy (cue=%d, ok=%d)",
                static_cast<unsigned>(e.seatOccupant), withCue ? 1 : 0, ok ? 1 : 0);
        return;
    }
    if (RedStopOff()) return;
    const bool ok = A::EngineStop(e.actor, e.driveSounding);
    if (ok) {
        e.engineShown = false;
        e.driveSounding = false;
        e.throttle = false;   // the keys went with the seat; the next driver's block says its own
    }
    if (DE::On()) DE::Note(DE::kEngine, 1, ok ? 1 : 0, 0, 0.f, 0.f, 0.f, DE::KeyTag(e.key));
    UE_LOGI("atv_engine: the engine stopped on this peer's copy (ok=%d)", ok ? 1 : 0);
}

// The seat table announced a change of the driver (atv_seat_table.h). A snapshot's seat (the stamp that carries `adopt`)
// starts no cue.
void OnSeatEngine(const coop::atv_seat_table::Change& c) {
    if (c.occupantBefore == c.occupantAfter) return;   // a syncer or rider change
    AtvEntry* const e = FindEntryMutable(*c.key);
    if (e) SettleEngine(*e, RedAdoptCue() || std::strcmp(c.why, coop::atv_seat_table::kWhyAdopt) != 0, false);
}

// The game's dismount reads `player` (a valid one, or it does nothing, ATV.cpp:4048-4056), so a dismount of this peer's own
// player is the one that switched the sounds off. Its PRE reads whose it is; its POST, after the body's sound writes, settles.
sg::Verdict OnDismountPre(const sg::Call& call) {
    g_dismountOfLocal = IsLocalOccupant(call.object, coop::players::Registry::Get().Local());
    return sg::Verdict::Run;
}

// Why the dismount's POST and not `dismounted()` (ATV.cpp:4004, an empty hook called BEFORE the sound writes of :584-644): the
// POST runs after them. The sit's own start comes after a Delay(0) (:761), later than any hook of the sit, so the sit
// is not watched: a seat that is another peer's ends sounding either way, and a seat that is this peer's is never started here.
void OnDismountPost(const sg::Call& call) {
    if (!g_dismountOfLocal) return;
    g_dismountOfLocal = false;
    AtvEntry* const e = FindEntryByActor(call.object);
    if (e) SettleEngine(*e, false, true);   // the engine was running all along: no start cue
}

}  // namespace

void InstallEngineSound() {
    coop::atv_seat_table::OnChange(&OnSeatEngine);
    g_watchRegistered = sg::WatchName(kRowDismount, kTag, &OnDismountPre, &OnDismountPost);
    if (!g_watchRegistered)
        UE_LOGE("atv_engine: the watch on ATV_C::dismount did not register -- a seat yielded here leaves the engine silent");
}

void SettleEngineWatch() {
    if (g_watchSettled || !g_watchRegistered || !sg::NameWatchSettled(kRowDismount, kTag)) return;
    g_watchSettled = true;
    if (!sg::NameWatchLive(kRowDismount, kTag))
        UE_LOGW("atv_engine: the watch on ATV_C::dismount settled dead -- a seat yielded here leaves the engine silent");
}

// The drive sound follows the driver's throttle held without the brake (the game's isDrive, ATV.cpp:4229-4274), on a copy
// that shows the engine. Called at a throttle edge, a brake change and the engine's start.
void SteerDriveSound(AtvEntry& e) {
    const bool drive = e.engineShown && e.throttle && !A::GetBrake(e.actor);
    if (drive == e.driveSounding) return;
    if (drive && RedThrottleOff()) return;
    if (A::DriveSound(e.actor, drive)) e.driveSounding = drive;
    if (!e.driveSaid) {
        e.driveSaid = true;
        UE_LOGI("atv_engine: the drive sound of '%ls' is %s on this peer's copy (said once per ATV)", e.key.c_str(),
                e.driveSounding ? "on" : "off");
    }
}

void TakeThrottle(AtvEntry& e, uint8_t driveBits) {
    const bool throttle = (driveBits & coop::net::kAtvThrottle) != 0;
    if (throttle == e.throttle) return;
    e.throttle = throttle;
    const bool shown = e.engineShown && !e.localSeated;
    if (shown) SteerDriveSound(e);
    if (DE::On()) {
        // The drive-start component as the steer left it, read at the edge: the sound it plays follows the throttle, the
        // brake and the ATV's own course, so a later read says what the ATV did since, not what the edge made.
        int32_t driveActive = -1;
        bool on = false;
        if (shown && A::ReadEngineComponentActive(e.actor, A::EngineComponent::DriveStart, on)) driveActive = on ? 1 : 0;
        DE::Note(DE::kThrottle, throttle ? 1 : 0, shown ? 1 : 0, driveActive, 0.f, 0.f, 0.f, DE::KeyTag(e.key));
    }
}

}  // namespace coop::atv_sync
