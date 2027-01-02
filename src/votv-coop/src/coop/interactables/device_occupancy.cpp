// coop/interactables/device_occupancy.cpp -- the local lifecycle of the device claim: the claim records and their
// drivers (the interface edge, the lanes), the three verbs that end a record, the force-exit and the SAT later-exit.
// See coop/interactables/device_occupancy.h.

#include "coop/interactables/device_occupancy.h"

#include "device_occupancy_internal.h"  // co-located private header (src tree, not include/)

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/interactables/claim_classes.h"
#include "coop/net/session.h"
#include "coop/object_content/kinds/paper_drawable.h"  // a paper's drawing is written before its screen is forced shut
#include "coop/player/body_pointer.h"
#include "coop/player/players_registry.h"
#include "coop/props/prop_sound.h"
#include "coop/session/net_pump.h"  // TickSerial: the aim memo's freshness clock

#include "ue_wrap/actors/notebook.h"  // a notebook's open text is committed before the host's end
#include "ue_wrap/desk/device_screen.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/facts/function_row.h"

#include <atomic>
#include <chrono>
#include <string>
#include <utility>
#include <vector>

namespace coop::device_occupancy {

using claim_table::SendClaim;
using claim_table::BusyByOther;

namespace {

// The SAT terminal's own enter, which panel_SATconsole_C calls three frames after it enters the player's interface.
UE_FACT_FN(kRowConsoleEnter, "device_occupancy", L"ui_console_C", L"Enter", Declared);
constexpr int kTagConsoleEnter = 0x44434E45;  // 'DCNE'

namespace DS = ue_wrap::device_screen;
namespace sg = ue_wrap::script_gate;
namespace N  = ue_wrap::notebook;
using Clock = std::chrono::steady_clock;

std::atomic<coop::net::Session*> g_session{nullptr};

// The lanes (RegisterLane): a lane's id is its index. They outlive a session, as the registry of ClaimEnded does.
struct Lane {
    std::string name;
    EndFn end = nullptr;
    uint32_t keepMaxMs = 0;
    LaneStats stats;
};
std::vector<Lane> g_lanes;

// The local claim of one key (game thread only): which drivers hold it, and the host's grant it carries. A peer may
// hold several keys. The record exists while a driver holds it; the last Drop removes it. `sendPending` holds a
// claim that could not ship yet (slot unassigned, send refused), retried each tick and gone with the record, so a
// stale claim never ships after exit. `endPending`: the host asked this peer to end the claim; the interface does not
// re-enter it meanwhile (Claim answers Busy), a lane may still join it. `name`: the device's display name, from the
// aim memo of the press that entered it, for the lines said when the host ends the claim.
struct Record {
    std::wstring key;
    std::wstring name;
    uint8_t gen = 0;
    uint16_t drivers = 0;   // bit 0 the interface, bit 1 + id a lane
    bool endPending = false;
    bool sendPending = false;
    Clock::time_point laneSince[kMaxLanes] = {};
};
std::vector<Record> g_records;

// The claim the interface driver holds, the widget the edge poll saw last, and whether the local player is knocked down.
std::wstring g_ifaceKey;
void* g_localWidget = nullptr;
bool g_localDown = false;

constexpr uint16_t Mask(Driver d) { return static_cast<uint16_t>(1u << d.bit); }
constexpr bool IsLane(Driver d) { return d.bit >= 1 && d.bit <= kMaxLanes; }
constexpr LaneId LaneOf(Driver d) { return static_cast<LaneId>(d.bit - 1); }

Record* FindRecord(const std::wstring& key) {
    for (Record& r : g_records)
        if (r.key == key) return &r;
    return nullptr;
}

// The lanes told that the local claim `key` is over, whichever way it ended (RegisterClaimEnded).
std::vector<ClaimEndedFn> g_claimEnded;
void FireClaimEnded(const std::wstring& key) {
    for (ClaimEndedFn fn : g_claimEnded) fn(key.c_str());
}

// The lanes told that the open interface took the local claim `key` (RegisterClaimBegan).
std::vector<ClaimBeganFn> g_claimBegan;
void FireClaimBegan(const std::wstring& key) {
    for (ClaimBeganFn fn : g_claimBegan) fn(key.c_str());
}

// The lanes told of a free that carries a revision (RegisterFreeRev).
std::vector<FreeRevFn> g_freeRev;

// The lane told of the host's end or refusal of a claim of a key of its prefix (RegisterHostVerdict): one per prefix.
struct VerdictLane {
    std::wstring prefix;
    HostVerdictFn fn;
};
std::vector<VerdictLane> g_hostVerdict;

// Each lane that holds a driver in `drivers` is told `cause` and the host's `reason` byte (0: none); an EndFn may Drop,
// so the mask is a copy.
void TellLanes(uint16_t drivers, const std::wstring& key, EndCause cause, uint8_t reason = 0) {
    for (size_t id = 0; id < g_lanes.size(); ++id)
        if ((drivers & (1u << (1 + id))) && g_lanes[id].end) g_lanes[id].end(key.c_str(), cause, reason);
}

// Remove the record of `key`; the drivers it held (0 when it was not there).
uint16_t TakeRecord(const std::wstring& key) {
    for (size_t i = 0; i < g_records.size(); ++i) {
        if (g_records[i].key != key) continue;
        const uint16_t drivers = g_records[i].drivers;
        g_records.erase(g_records.begin() + static_cast<std::ptrdiff_t>(i));
        return drivers;
    }
    return 0;
}

// The display name the aim memo holds for `key` while it is fresh (the press that enters a device writes it), else none.
std::wstring FreshMemoName(const std::wstring& key) {
    const bool fresh = !claim_deny_gate::MemoKey().empty() && claim_deny_gate::MemoKey() == key &&
                       coop::net_pump::TickSerial() <= claim_deny_gate::MemoLastTick();
    return fresh ? claim_deny_gate::MemoName() : std::wstring();
}

void AddDriver(Record& r, Driver d) {
    const uint16_t m = Mask(d);
    if (r.drivers & m) return;
    r.drivers |= m;
    if (IsLane(d)) {
        r.laneSince[LaneOf(d)] = Clock::now();
        ++g_lanes[LaneOf(d)].stats.claimedOnClose;
    } else {
        g_ifaceKey = r.key;
        FireClaimBegan(r.key);
        if (r.name.empty()) r.name = FreshMemoName(r.key);
    }
}

// The last driver is gone: the claim ends. The release goes out (the host erases its row whether or not it is
// connected, and tells the peers when it is), ClaimEnded fires once.
void ReleaseRecord(coop::net::Session* s, const std::wstring& key) {
    TakeRecord(key);
    UE_LOGI("device_occupancy: local EXIT '%ls' -- releasing", key.c_str());
    if (s) {
        if (s->role() == coop::net::Role::Host) {
            claim_table::End(s, key, claim_table::EndWhy::Release);
        } else if (s->connected()) {
            SendClaim(s, key, LocalSlot(), coop::net::claim_op::kRelease, 0);
        }
    }
    FireClaimEnded(key);
}

void DropDriver(const std::wstring& key, Driver d, bool byBound) {
    if (d.bit > kMaxLanes) return;  // kNoLane's driver: nothing holds it
    Record* r = FindRecord(key);
    if (!r || !(r->drivers & Mask(d))) return;
    r->drivers = static_cast<uint16_t>(r->drivers & ~Mask(d));
    if (IsLane(d) && !byBound) ++g_lanes[LaneOf(d)].stats.releasedByAck;
    if (!IsLane(d) && g_ifaceKey == key) g_ifaceKey.clear();
    // The drill's red arm (never set in play): only the open interface holds the claim, a lane's driver does not.
    static const bool laneOff = coop::config::ResolveFlag(coop::config_registry::rows::claims_lane_off);
    if (laneOff ? (r->drivers & Mask(kInterface)) != 0 : r->drivers != 0) return;
    ReleaseRecord(ActiveSession(), key);
}

// A lane's driver that outlived its keepMaxMs is dropped, told Expired and counted. Cheap when no claim is held.
void ScanLanes() {
    if (g_records.empty()) return;
    const auto now = Clock::now();
    struct Due {
        std::wstring key;
        LaneId lane;
    };
    std::vector<Due> due;
    for (const Record& r : g_records)
        for (size_t id = 0; id < g_lanes.size(); ++id)
            if ((r.drivers & (1u << (1 + id))) &&
                now - r.laneSince[id] >= std::chrono::milliseconds(g_lanes[id].keepMaxMs))
                due.push_back({r.key, static_cast<LaneId>(id)});
    for (const Due& d : due) {
        Lane& lane = g_lanes[d.lane];
        ++lane.stats.droppedByBound;
        if (lane.end) lane.end(d.key.c_str(), EndCause::Expired, 0);
        DropDriver(d.key, LaneDriver(d.lane), true);
    }
}

// Every record ends without a verb of its own: the world is gone (the release of each still goes out, the host's
// own row erased whether or not it is connected: gating that on the connection let a solo host strand its claim
// across a world transition, and the stale row then shipped in the connect snapshot and denied every later joiner
// until session end) or the session is (nothing to send). Lanes are told Closed, ClaimEnded fires.
void CloseAll(coop::net::Session* s, bool sendReleases) {
    std::vector<Record> records;
    records.swap(g_records);
    g_ifaceKey.clear();
    for (const Record& r : records) {
        if (sendReleases && s) {
            if (s->role() == coop::net::Role::Host) {
                claim_table::End(s, r.key, claim_table::EndWhy::WorldDown);
            } else if (s->connected()) {
                SendClaim(s, r.key, LocalSlot(), coop::net::claim_op::kRelease, 0);
            }
        }
        TellLanes(r.drivers, r.key, EndCause::Closed);
        FireClaimEnded(r.key);
    }
}

// The local player fell: each lane that holds a driver on a record is told the claim is to end (Requested), as when the host
// asks for it. A lane finishes what it owes and Drops, so the release of the claim follows the claim on the reliable
// stream; one that still waits for the host's answer keeps its driver until the answer or its own bound. The
// interface driver is not asked: the tick drops it. An EndFn may Drop, so the keys are copied first.
void AskLanesToEndOnFall() {
    struct Held {
        std::wstring key;
        uint16_t drivers;
    };
    std::vector<Held> held;
    for (const Record& r : g_records)
        if (r.drivers & ~Mask(kInterface)) held.push_back({r.key, r.drivers});
    for (const Held& h : held) TellLanes(h.drivers, h.key, EndCause::Requested);
}

// Force the local player out of its current interface, with the deny click and the chat line of `why` (`quiet`: with
// neither). The record is gone already (a quiet exit is the exception: the record still stands and its falling edge
// drops the interface driver), so the resulting falling edge (next tick) sees no interface claim and sends no release.
// `name` is the device's display name, the record's when it had one.
void ForceExitLocal(void* local, const std::wstring& key, uint8_t holder, LoseWhy why, const std::wstring& name,
                    bool quiet) {
    if (DS::ForceExitInterface(local)) {
        UE_LOGI("device_occupancy: FORCE-EXIT local from '%ls' (held by slot %u)",
                key.c_str(), static_cast<unsigned>(holder));
    } else {
        UE_LOGW("device_occupancy: force-exit dispatch failed for '%ls' -- player keeps "
                "the screen until its own exit (claim stays with slot %u)",
                key.c_str(), static_cast<unsigned>(holder));
    }
    if (quiet) return;
    coop::prop_sound::PlayDenyClick(local);
    // The notice for every force-exit surface (the rising-edge immediate deny, the lost-race verdict, the host's end
    // and its refusal). The unit name is the record's, or the aim memo's while the loser's own press wrote it moments
    // ago; with neither the line names no device.
    claim_deny_gate::PushLoseLine(why, key, name.empty() ? FreshMemoName(key) : name, holder);
}

// A SAT console's refusal waits for the panel's own enter before it exits the player: the panel's use enters the
// interface, then (panel_SATconsole_C, DelayFrames(3) and the ubergraph resumed at @96) calls the terminal's Enter, and an
// exit before that left the next console entered closed again at once. The terminal's Enter is watched: each run is
// counted, and a refusal is due once one has run since the interface was entered. Other devices exit at once.
uint32_t g_enterSerial = 0;  // the Enters of the local player's shown interface run so far
uint32_t g_edgeSerial = 0;   // g_enterSerial when the local player's interface was last entered
bool g_enterTried = false;

// Only an Enter of the interface the local player shows counts: another terminal's (a kept host terminal) is not its entry.
void OnConsoleEnterPost(const sg::Call& c) {
    void* const local = coop::players::Registry::Get().Local();
    if (local && c.object && c.object == DS::ReadActiveInterface(local)) ++g_enterSerial;
}

void WatchConsoleEnter() {
    if (g_enterTried) return;
    g_enterTried = true;
    if (!sg::WatchName(kRowConsoleEnter, kTagConsoleEnter, nullptr, OnConsoleEnterPost))
        UE_LOGW("device_occupancy: the SAT terminal's Enter watch did not register -- a refused console's exit never comes");
}

struct LaterExit {
    std::wstring key;
    uint8_t holder = 0xFF;
    void* widget = nullptr;     // the interface the refusal is of
    uint32_t edgeSerial = 0;    // the enter count when that interface was entered
    LoseWhy why = LoseWhy::Race;
    std::wstring name;
    bool quiet = false;
};
LaterExit g_laterExit;

// Exit the local player from `key`, which `holder` holds: now, or a SAT console's once its panel's enter has run.
// `quiet` is the host's end request: the exit has no click and no line, and g_localWidget is left as it is, so the
// falling edge of the interface drops its driver from the record that still stands.
void DenyExit(void* local, const std::wstring& key, uint8_t holder, LoseWhy why, const std::wstring& name,
              bool quiet) {
    if (key.rfind(L"sat_", 0) == 0) {
        // A watch that is not live would never see the enter: the player is exited now, as at any other device.
        if (!sg::NameWatchLive(kRowConsoleEnter, kTagConsoleEnter)) {
            static bool said = false;
            if (!said) {
                said = true;
                UE_LOGW("device_occupancy: the SAT terminal's Enter watch is not live -- a refused console exits at once");
            }
            ForceExitLocal(local, key, holder, why, name, quiet);
            if (!quiet) g_localWidget = DS::ReadActiveInterface(local);
            return;
        }
        if (void* const widget = DS::ReadActiveInterface(local))
            g_laterExit = LaterExit{key, holder, widget, g_edgeSerial, why, name, quiet};
        return;
    }
    ForceExitLocal(local, key, holder, why, name, quiet);
    if (!quiet) g_localWidget = DS::ReadActiveInterface(local);
}

}  // namespace

coop::net::Session* ActiveSession() {
    return g_session.load(std::memory_order_acquire);
}

uint8_t LocalSlot() {
    return coop::players::Registry::Get().LocalPeerId();
}

// The SAT console drill's red arm: every console claims the one key "sat", as before each had its own (a developer knob,
// off). Both places a claim key is made go through it, so the table never holds a per-console key while it is on.
std::wstring ConsoleKey(std::wstring key) {
    static const bool oneKey = coop::config::ResolveFlag(coop::config_registry::rows::sat_console_one_key);
    return oneKey && key.rfind(L"sat_", 0) == 0 ? std::wstring(L"sat") : key;
}

LaneId RegisterLane(const char* name, EndFn end, uint32_t keepMaxMs) {
    if (!name || !end) return kNoLane;
    for (size_t i = 0; i < g_lanes.size(); ++i)
        if (g_lanes[i].name == name) return static_cast<LaneId>(i);
    if (g_lanes.size() >= static_cast<size_t>(kMaxLanes)) {
        UE_LOGW("device_occupancy: lane '%s' not registered -- the lane table is full", name);
        return kNoLane;
    }
    Lane lane;
    lane.name = name;
    lane.end = end;
    lane.keepMaxMs = keepMaxMs;
    g_lanes.push_back(std::move(lane));
    return static_cast<LaneId>(g_lanes.size() - 1);
}

// CLIENT: the key's class holds the claim back (the host does not know the object yet).
static bool ClaimWaits(const std::wstring& key) {
    coop::claim_classes::Rule cls;
    return coop::claim_classes::Lookup(key, &cls) && cls.waits && cls.waits(key.c_str());
}

ClaimResult Claim(const wchar_t* keyW, Driver d, uint8_t* holderOut, uint8_t* refusalOut) {
    if (holderOut) *holderOut = 0xFF;
    if (refusalOut) *refusalOut = coop::net::claim_refusal::kNone;
    const std::wstring key = keyW ? keyW : L"";
    auto* s = ActiveSession();
    if (!s || key.empty() || d.bit > kMaxLanes || (IsLane(d) && LaneOf(d) >= g_lanes.size()))
        return ClaimResult::Busy;
    // A key this peer already holds: the driver joins the record. While the host's end of it is pending a lane may
    // still join, which is how a notebook's close flushes its text first; the interface may not enter a device that is
    // being ended.
    if (Record* r = FindRecord(key)) {
        if (r->endPending && !IsLane(d) && !(r->drivers & Mask(d))) return ClaimResult::Busy;
        AddDriver(*r, d);
        return ClaimResult::Granted;
    }
    const uint8_t mySlot = LocalSlot();
    Record rec;
    rec.key = key;
    if (s->role() == coop::net::Role::Host) {
        // The host arbitrates its own claim directly.
        const claim_table::GrantResult g = claim_table::Grant(s, key, mySlot, claim_table::GrantCause::Claim);
        if (!g.granted) {
            // The host's own claim is held to the same classes as a client's: a refusal is seen here at once.
            if (g.refusal != coop::net::claim_refusal::kNone)
                UE_LOGI("claims: refused '%ls' -- %s", key.c_str(), claim_table::RefusalName(g.refusal));
            if (holderOut) *holderOut = g.holder;
            if (refusalOut) *refusalOut = g.refusal;
            return ClaimResult::Busy;
        }
        rec.gen = claim_table::GenOf(key);
        UE_LOGI("device_occupancy: HOST claimed '%ls'", key.c_str());
    } else {
        uint8_t holder = 0xFF;
        if (BusyByOther(key, mySlot, &holder)) {
            // Known busy locally: lose immediately, no round-trip.
            if (holderOut) *holderOut = holder;
            return ClaimResult::Busy;
        }
        if (mySlot != 0xFF && s->connected() && !ClaimWaits(key)) {
            SendClaim(s, key, mySlot, coop::net::claim_op::kClaim, 0);  // optimistic: stay in, host arbitrates
            UE_LOGI("device_occupancy: CLIENT claim '%ls' requested (slot %u, optimistic)",
                    key.c_str(), static_cast<unsigned>(mySlot));
        } else {
            rec.sendPending = true;  // no slot, not connected or held back by its class -- retried by the tick
        }
    }
    AddDriver(rec, d);
    g_records.push_back(std::move(rec));
    return ClaimResult::Granted;
}

void Drop(const wchar_t* key, Driver d) {
    if (key) DropDriver(key, d, false);
}

void Lose(const std::wstring& keyIn, LoseWhy why, uint8_t holder, uint8_t reason) {
    const std::wstring key = keyIn;  // the caller's may be the record's own
    const Record* found = FindRecord(key);
    if (!found) return;
    const std::wstring name = found->name;
    const uint16_t drivers = TakeRecord(key);
    const bool onInterface = (drivers & Mask(kInterface)) != 0;
    if (g_ifaceKey == key) g_ifaceKey.clear();
    TellLanes(drivers, key, EndCause::Lost, reason);
    FireClaimEnded(key);
    if (!onInterface) return;
    void* local = coop::players::Registry::Get().Local();
    if (!local) return;  // world down -- nothing to exit
    UE_LOGI("device_occupancy: lost '%ls' (%s, slot %u) -- force-exiting", key.c_str(),
            why == LoseWhy::Race ? "another holds it" : why == LoseWhy::EndedByHost ? "the host ended it" : "refused",
            static_cast<unsigned>(holder));
    DenyExit(local, key, holder, why, name, false);
}

void EndLocal(const std::wstring& keyIn) {
    const std::wstring key = keyIn;
    Record* r = FindRecord(key);
    if (!r) return;
    if ((r->drivers & Mask(kInterface)) && g_ifaceKey == key) {
        if (void* local = coop::players::Registry::Get().Local()) {
            // The interface is closed by the game's own forced exit: no click, and ClaimEnded is not told here (the
            // falling edge Drops the driver, g_localWidget being left as it is). An open notebook editor runs its
            // own quit first, so the text typed since its last commit reaches the record. A SAT console's exit waits
            // for its panel's own enter, as a refusal's does (DenyExit), and is as quiet.
            void* const widget = DS::ReadActiveInterface(local);
            if (widget && N::IsEditorWidget(widget)) N::CallQuit(widget, false);
            // A paper's drawing is read by its own lane, with no quit call, before the screen is forced shut. A stroke still in
            // progress at a forced close (the mouse down) is not on the paper's target yet: the widget commits it at its own
            // mouse-up or quit, so it is not read and not sent (the fall below is the same).
            if (widget && N::IsPaperDrawWidget(widget))
                coop::object_content::paper_drawable::OnClose(N::PaperOf(widget), "the host's end request");
            if (key.rfind(L"sat_", 0) == 0)
                DenyExit(local, key, 0xFF, LoseWhy::EndedByHost, std::wstring(), true);
            else if (!DS::ForceExitInterface(local))
                UE_LOGW("device_occupancy: the interface of '%ls' did not close at the host's end request", key.c_str());
        }
    }
    r = FindRecord(key);  // the quit may have claimed a lane on the record
    if (!r) return;
    r->endPending = true;
    UE_LOGI("device_occupancy: the host ended '%ls' -- told the open interface and the lanes", key.c_str());
    TellLanes(r->drivers, key, EndCause::Requested);
}

void NoteGrant(const std::wstring& key, uint8_t gen) {
    if (Record* r = FindRecord(key)) r->gen = gen;
}

bool GenIs(const std::wstring& key, uint8_t gen) {
    const Record* r = FindRecord(key);
    return r && gen != 0 && r->gen == gen;
}

void Refused(const std::wstring& key, uint8_t reason) {
    // A refusal answers a claim the host did not grant; a record that already carries a generation is a granted
    // claim, and the refusal is of an older one.
    const Record* r = FindRecord(key);
    if (!r || r->gen != 0) return;
    UE_LOGI("claims: refused '%ls' -- %s", key.c_str(), claim_table::RefusalName(reason));
    claim_table::Note(dev::Seen::RefusedHere, key, 0xFF, 0, reason);
    Lose(key, LoseWhy::Refused, 0xFF, reason);
}

void Install(coop::net::Session* session) {
    device_classes::Register();
    g_session.store(session, std::memory_order_release);
    claim_deny_gate::InstallObservers();
    WatchConsoleEnter();
    desk_fsm_hold::InstallListeners();
}

void Tick() {
    auto* s = ActiveSession();
    if (!s || !s->running()) return;
    // The lanes' keep bounds first, so no early return below can skip them.
    ScanLanes();
    claim_table::FlushTally();
    claim_table::HostTick(s);
    TickHeldRows();
    // The desk FSM-hold reconciler runs regardless of the widget layer (a remote ping needs no
    // local screen resolved).
    desk_fsm_hold::ReconcileDeskFsmHold(s);
    if (!DS::EnsureResolved()) return;
    void* local = coop::players::Registry::Get().Local();
    if (!local) {
        // World down (a level transition or a flee): the screens are gone with the world.
        CloseAll(s, true);
        g_localWidget = nullptr;
        g_laterExit = LaterExit{};
        g_localDown = false;
        return;
    }

    // A ragdolled or dead player cannot stay seated in a device even if the game's ragdoll path left
    // activeInterface set: while down, every tick exits an interface that shows (an editor's own quit first, while
    // its record still stands for the text to ship), drops the interface driver, and keeps the baseline null, so no
    // rising edge is taken while down and an interface that outlived its exit meets the stand-up as a rising edge,
    // which claims it. On the tick of the fall each lane is told its claim is to end, the claim's release following
    // its claim on the reliable stream. The host's own fall is raised by the ragdollMode watch for its reconcile
    // (desk_fsm_hold), which ends the host's claims as it ends a client's. The dev red occupancy_knockdown_off skips
    // this whole half and the host's end, as before the lane.
    static const bool knockdownOff =
        coop::config::ResolveFlag(coop::config_registry::rows::occupancy_knockdown_off);
    bool isRagdoll = false, dead = false;
    const bool down = !knockdownOff && ue_wrap::engine::ReadMainPlayerRagdollState(local, isRagdoll, dead) &&
                      (isRagdoll || dead);
    if (down) {
        if (void* const widget = DS::ReadActiveInterface(local)) {
            if (N::IsEditorWidget(widget)) N::CallQuit(widget, false);
            if (N::IsPaperDrawWidget(widget)) coop::object_content::paper_drawable::OnClose(N::PaperOf(widget), "the player fell");
            DS::ForceExitInterface(local);
        }
        if (!g_ifaceKey.empty()) DropDriver(std::wstring(g_ifaceKey), kInterface, false);
        if (!g_localDown) AskLanesToEndOnFall();
        g_laterExit = LaterExit{};
        g_localWidget = nullptr;
        g_localDown = true;
        return;
    }
    g_localDown = false;

    const uint8_t mySlot = LocalSlot();

    // A SAT console's refusal: the refused screen stays up until the panel's own enter has run, then the player is exited
    // from it, and only while it still shows that screen. A player who has left or gone elsewhere is exited from nothing,
    // and the interface read below takes the edge.
    if (!g_laterExit.key.empty()) {
        void* const shown = DS::ReadActiveInterface(local);
        const bool same = shown && shown == g_laterExit.widget &&
                          ConsoleKey(DS::ClassifyWidgetClaimKey(shown)) == g_laterExit.key;
        if (same && g_enterSerial == g_laterExit.edgeSerial) return;
        const LaterExit e = std::move(g_laterExit);
        g_laterExit = LaterExit{};
        if (same) {
            ForceExitLocal(local, e.key, e.holder, e.why, e.name, e.quiet);
            if (!e.quiet) g_localWidget = DS::ReadActiveInterface(local);
            return;
        }
    }

    // The pending claim retry: the rising edge fired before the slot was assigned or before the
    // channel accepted the send (a menu-window client). A record's end clears this, so a retry
    // can never ship a stale claim.
    if (mySlot != 0xFF && s->connected()) {
        for (Record& r : g_records) {
            if (!r.sendPending || ClaimWaits(r.key)) continue;
            SendClaim(s, r.key, mySlot, coop::net::claim_op::kClaim, 0);
            r.sendPending = false;
            UE_LOGI("device_occupancy: pending claim '%ls' sent (slot %u)",
                    r.key.c_str(), static_cast<unsigned>(mySlot));
        }
    }

    void* w = DS::ReadActiveInterface(local);
    coop::body_pointer::InScreen(w != nullptr);
    if (w == g_localWidget) return;  // no edge -- the per-tick steady state

    // The falling edge (or a direct widget switch): the interface driver drops. A lane that still holds the key keeps
    // the claim; otherwise it is released.
    if (!g_ifaceKey.empty()) DropDriver(std::wstring(g_ifaceKey), kInterface, false);

    // The rising edge: classify and claim.
    if (w) {
        g_edgeSerial = g_enterSerial;
        const std::wstring key = ConsoleKey(DS::ClassifyWidgetClaimKey(w));
        // A paper whose copy of the host's picture is still owed is not opened (the whiteboard's pen-down gate, taken at the
        // screen's opening): no claim is asked, the lane has said why, and the screen is closed quietly.
        if (!key.empty() && N::IsPaperDrawWidget(w) &&
            coop::object_content::paper_drawable::OpenRefused(N::PaperOf(w))) {
            ForceExitLocal(local, key, 0xFF, LoseWhy::Refused, std::wstring(), true);
            g_localWidget = DS::ReadActiveInterface(local);
            return;
        }
        if (!key.empty()) {
            uint8_t holder = 0xFF;
            if (Claim(key.c_str(), kInterface, &holder) == ClaimResult::Busy) {
                // Known busy locally: lose immediately, no round-trip.
                if (holder != 0xFF)
                    UE_LOGI("device_occupancy: entered '%ls' but slot %u holds it -- immediate deny",
                            key.c_str(), static_cast<unsigned>(holder));
                DenyExit(local, key, holder, holder != 0xFF ? LoseWhy::Race : LoseWhy::Refused, std::wstring(), false);
                if (!g_laterExit.key.empty()) g_localWidget = w;  // the exit comes later; this is no new edge
                return;
            }
        }
    }
    g_localWidget = w;
}

void RegisterClaimEnded(ClaimEndedFn fn) {
    if (!fn) return;
    for (ClaimEndedFn f : g_claimEnded)
        if (f == fn) return;
    g_claimEnded.push_back(fn);
}

void RegisterClaimBegan(ClaimBeganFn fn) {
    if (!fn) return;
    for (ClaimBeganFn f : g_claimBegan)
        if (f == fn) return;
    g_claimBegan.push_back(fn);
}

void RegisterFreeRev(FreeRevFn fn) {
    if (!fn) return;
    for (FreeRevFn f : g_freeRev)
        if (f == fn) return;
    g_freeRev.push_back(fn);
}

void NoteFreeRev(const std::wstring& key, uint32_t rev, uint8_t endingSlot) {
    for (FreeRevFn fn : g_freeRev) fn(key.c_str(), rev, endingSlot);
}

void RegisterHostVerdict(const wchar_t* prefix, HostVerdictFn fn) {
    if (!prefix || !*prefix || !fn) return;
    for (const VerdictLane& v : g_hostVerdict) {
        if (v.prefix != prefix) continue;
        if (v.fn != fn) UE_LOGE("device_occupancy: the prefix '%ls' already has a host-verdict hook -- the second is refused", prefix);
        return;
    }
    if (g_hostVerdict.size() >= static_cast<size_t>(kMaxLanes)) {
        UE_LOGE("device_occupancy: no host-verdict slot left for the prefix '%ls'", prefix);
        return;
    }
    g_hostVerdict.push_back(VerdictLane{prefix, fn});
}

void NoteHostVerdict(const std::wstring& key, uint8_t slot, uint8_t op, uint8_t reason) {
    for (const VerdictLane& v : g_hostVerdict) {
        if (key.compare(0, v.prefix.size(), v.prefix) != 0) continue;
        v.fn(key.c_str(), slot, op, reason);
        return;
    }
}

bool AnnounceRev(int peerSlot, const wchar_t* key, uint32_t rev) {
    auto* s = ActiveSession();
    if (!s || !key || s->role() != coop::net::Role::Host || !s->connected()) return false;
    if (peerSlot < 1 || peerSlot >= coop::net::kMaxPeers) return false;   // a client's slot: never the host's own
    return claim_table::SendAnnounce(s, peerSlot, key, rev);
}

bool LocalHolds(const wchar_t* key) {
    return key && FindRecord(key) != nullptr;
}

bool LocalClaimUnanswered(const wchar_t* key) {
    auto* s = ActiveSession();
    const Record* const r = key ? FindRecord(key) : nullptr;
    return r && r->gen == 0 && s && s->role() != coop::net::Role::Host;
}

std::wstring SatClaimKey(void* panel) {
    return panel && DS::EnsureResolved() ? ConsoleKey(DS::ClassifyDeviceActorClaimKey(panel)) : std::wstring();
}

namespace dev {

LaneStats LaneStatsOf(const char* lane) {
    for (const Lane& l : g_lanes)
        if (lane && l.name == lane) return l.stats;
    return LaneStats{};
}

uint16_t DriversOf(const wchar_t* key) {
    const Record* r = key ? FindRecord(key) : nullptr;
    return r ? r->drivers : uint16_t{0};
}

}  // namespace dev

void OnDisconnect(coop::subsystems::DisconnectEdge edge) {
    // The host's last client left and the session lives on. Each leaver's rows, its dead and fall bits and its cooldown
    // markers went with its slot (OnDisconnectForSlot), so every record, row, driver and pending exit still standing is
    // the host's own.
    if (edge == coop::subsystems::DisconnectEdge::LastPeerLeft) return;
    desk_fsm_hold::ForgetAllDead();
    claim_table::Clear();
    CloseAll(nullptr, false);
    g_localWidget = nullptr;
    g_laterExit = LaterExit{};
    g_localDown = false;
    for (Lane& lane : g_lanes) lane.stats = LaneStats{};
    claim_deny_gate::ResetOnDisconnect();
    coop::body_pointer::OnDisconnect();
    desk_fsm_hold::ResetOnDisconnect();
}

}  // namespace coop::device_occupancy
