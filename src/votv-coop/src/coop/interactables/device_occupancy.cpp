// coop/interactables/device_occupancy.cpp -- the local lifecycle of the device claim: the interface edge, the
// force-exit and the SAT later-exit, the lane registries. See coop/interactables/device_occupancy.h.

#include "coop/interactables/device_occupancy.h"

#include "device_occupancy_internal.h"  // co-located private header (src tree, not include/)

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/props/prop_sound.h"
#include "coop/session/net_pump.h"  // TickSerial: the aim memo's freshness clock

#include "ue_wrap/desk/device_screen.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/facts/function_row.h"

#include <atomic>
#include <mutex>
#include <string>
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

std::atomic<coop::net::Session*> g_session{nullptr};

// The local claim edge state (game thread only). The widget is the active interface pointer
// last seen (the edge detector); the key is the claim we currently hold or requested (empty:
// none). The pending flag holds a claim that could not ship yet (slot unassigned, send
// refused), retried each tick and cleared by the falling edge so a stale claim never ships
// after exit.
void* g_localWidget = nullptr;
std::wstring g_localKey;
bool g_pendingSend = false;

// The lanes that ask a release of the local claim to wait (RegisterReleaseHold).
std::vector<ReleaseHoldFn> g_releaseHolds;
bool ReleaseHeld(const std::wstring& key) {
    bool held = false;
    for (ReleaseHoldFn fn : g_releaseHolds) held = fn(key.c_str()) || held;
    return held;
}
// True while a release waits on a hold: the old claim is still ours and the edge is read again next tick.
bool g_holdPending = false;

// The lanes told that the local claim `key` is over, whichever way it ended (RegisterClaimEnded).
std::vector<ClaimEndedFn> g_claimEnded;
void ClaimEnded(const std::wstring& key) {
    g_holdPending = false;
    for (ClaimEndedFn fn : g_claimEnded) fn(key.c_str());
}

// Force the local player out of its current interface, with the deny click. Clears the local
// claim state first so the resulting falling edge (next tick) sees an empty key and does not
// send a release for a claim we never owned.
void ForceExitLocal(void* local, const std::wstring& key, uint8_t holder) {
    g_localKey.clear();
    g_pendingSend = false;
    ClaimEnded(key);
    if (DS::ForceExitInterface(local)) {
        UE_LOGI("device_occupancy: FORCE-EXIT local from '%ls' (held by slot %u)",
                key.c_str(), static_cast<unsigned>(holder));
    } else {
        UE_LOGW("device_occupancy: force-exit dispatch failed for '%ls' -- player keeps "
                "the screen until its own exit (claim stays with slot %u)",
                key.c_str(), static_cast<unsigned>(holder));
    }
    coop::prop_sound::PlayDenyClick(local);
    // The busy notice for both force-exit surfaces (the rising-edge immediate deny and the
    // lost-race verdict). The unit name comes from the aim memo: the loser's own press wrote it
    // moments ago; a miss degrades to the claim-key text.
    const bool fresh = !claim_deny_gate::MemoKey().empty() && claim_deny_gate::MemoKey() == key &&
                       coop::net_pump::TickSerial() <= claim_deny_gate::MemoLastTick();
    claim_deny_gate::PushBusyLine(key, fresh ? claim_deny_gate::MemoName() : std::wstring(), holder);
}

// A SAT console's refusal waits for the panel's own enter before it exits the player: the panel's use enters the
// interface, then (panel_SATconsole_C, DelayFrames(3) and the ubergraph resumed at @96) calls the terminal's Enter, and an
// exit before that left the next console entered closed again at once. The terminal's Enter is watched: each run is
// counted, and a refusal is due once one has run since the interface was entered. Other devices exit at once.
uint32_t g_enterSerial = 0;  // the Enters of the local player's shown interface run so far
uint32_t g_edgeSerial = 0;   // g_enterSerial when the local player's interface was last entered
bool g_enterWatched = false;

// Only an Enter of the interface the local player shows counts: another terminal's (a kept host terminal) is not its entry.
void OnConsoleEnterPost(const sg::Call& c) {
    void* const local = coop::players::Registry::Get().Local();
    if (local && c.object && c.object == DS::ReadActiveInterface(local)) ++g_enterSerial;
}

void WatchConsoleEnter() {
    if (g_enterWatched) return;
    g_enterWatched = sg::WatchName(kRowConsoleEnter, kTagConsoleEnter, nullptr, OnConsoleEnterPost);
    if (!g_enterWatched)
        UE_LOGW("device_occupancy: the SAT terminal's Enter watch did not register -- a refused console's exit never comes");
}

struct LaterExit {
    std::wstring key;
    uint8_t holder = 0xFF;
    void* widget = nullptr;     // the interface the refusal is of
    uint32_t edgeSerial = 0;    // the enter count when that interface was entered
};
LaterExit g_laterExit;

// Exit the local player from `key`, which `holder` holds: now, or a SAT console's once its panel's enter has run.
void DenyExit(void* local, const std::wstring& key, uint8_t holder) {
    if (key.rfind(L"sat_", 0) == 0) {
        g_localKey.clear();
        g_pendingSend = false;
        // A watch that is not live would never see the enter: the player is exited now, as at any other device.
        if (!sg::NameWatchLive(kRowConsoleEnter, kTagConsoleEnter)) {
            static bool said = false;
            if (!said) {
                said = true;
                UE_LOGW("device_occupancy: the SAT terminal's Enter watch is not live -- a refused console exits at once");
            }
            ForceExitLocal(local, key, holder);
            g_localWidget = DS::ReadActiveInterface(local);
            return;
        }
        if (void* const widget = DS::ReadActiveInterface(local)) g_laterExit = LaterExit{key, holder, widget, g_edgeSerial};
        return;
    }
    ForceExitLocal(local, key, holder);
    g_localWidget = DS::ReadActiveInterface(local);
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

void LostRace(const coop::net::DeviceClaimPayload& p, const std::wstring& key, uint8_t mySlot) {
    // Lost the race: we are inside that device but the verdict names another slot, so the
    // game's own forced exit and the deny click.
    if (p.slot != mySlot && g_localKey == key) {
        void* local = coop::players::Registry::Get().Local();
        if (local) {
            UE_LOGI("device_occupancy: lost '%ls' to slot %u -- force-exiting",
                    key.c_str(), static_cast<unsigned>(p.slot));
            DenyExit(local, key, p.slot);
        } else {
            ClaimEnded(g_localKey);
            g_localKey.clear();  // world down -- nothing to exit
            g_pendingSend = false;
        }
    }
}

void Install(coop::net::Session* session) {
    g_session.store(session, std::memory_order_release);
    claim_deny_gate::InstallObservers();
    WatchConsoleEnter();
    desk_fsm_hold::InstallLifeListener();
}

void Tick() {
    auto* s = ActiveSession();
    if (!s || !s->running()) return;
    // The desk FSM-hold reconciler runs regardless of the widget layer (a remote ping needs no
    // local screen resolved).
    desk_fsm_hold::ReconcileDeskFsmHold(s);
    if (!DS::EnsureResolved()) return;
    void* local = coop::players::Registry::Get().Local();
    if (!local) {
        // World down (a level transition or a flee). If we held a claim, release it: the screen is
        // gone with the world. The host's table erase is unconditional (gating it on the connection
        // let a solo host strand its own claim across a world transition; the stale entry then
        // shipped in the connect snapshot and denied every later joiner until session end); only
        // the send needs a connection.
        if (!g_localKey.empty()) {
            if (s->role() == coop::net::Role::Host) {
                std::lock_guard<std::mutex> lk(claim_table::Mutex());
                claim_table::Busy().erase(g_localKey);
            }
            if (s->connected()) SendClaim(s, g_localKey, LocalSlot(), false);
            ClaimEnded(g_localKey);
        }
        g_localKey.clear();
        g_localWidget = nullptr;
        g_pendingSend = false;
        g_holdPending = false;
        g_laterExit = LaterExit{};
        return;
    }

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
            ForceExitLocal(local, e.key, e.holder);
            g_localWidget = DS::ReadActiveInterface(local);
            return;
        }
    }

    // The pending claim retry: the rising edge fired before the slot was assigned or before the
    // channel accepted the send (a menu-window client). The falling edge clears this, so a retry
    // can never ship a stale claim.
    if (g_pendingSend && !g_localKey.empty() && mySlot != 0xFF && s->connected()) {
        SendClaim(s, g_localKey, mySlot, true);
        g_pendingSend = false;
        UE_LOGI("device_occupancy: pending claim '%ls' sent (slot %u)",
                g_localKey.c_str(), static_cast<unsigned>(mySlot));
    }

    void* w = DS::ReadActiveInterface(local);
    if (w == g_localWidget && !g_holdPending) return;  // no edge -- the per-tick steady state

    // The falling edge (or a direct widget switch): release what we held, unless a lane asks the release to
    // wait. g_localWidget stays, so the edge is read again on the next tick; the claim stays ours meanwhile.
    // An interface that is up again while a release waits (one widget serves every notebook, so it is the
    // same pointer) finishes the hold first: the old claim goes, and the open is handled as a rising edge.
    if (!g_localKey.empty()) {
        if (!(g_holdPending && w) && ReleaseHeld(g_localKey)) {
            g_holdPending = true;
            return;
        }
        UE_LOGI("device_occupancy: local EXIT '%ls' -- releasing", g_localKey.c_str());
        if (s->role() == coop::net::Role::Host) {
            {
                std::lock_guard<std::mutex> lk(claim_table::Mutex());
                claim_table::Busy().erase(g_localKey);
            }
            if (s->connected()) SendClaim(s, g_localKey, mySlot, false);
        } else if (s->connected()) {
            SendClaim(s, g_localKey, mySlot, false);
        }
        ClaimEnded(g_localKey);
        g_localKey.clear();
        g_pendingSend = false;
    }
    g_holdPending = false;

    // The rising edge: classify and claim.
    if (w) {
        g_edgeSerial = g_enterSerial;
        const std::wstring key = ConsoleKey(DS::ClassifyWidgetClaimKey(w));
        if (!key.empty()) {
            uint8_t holder = 0xFF;
            if (BusyByOther(key, mySlot, &holder)) {
                // Known busy locally: lose immediately, no round-trip.
                UE_LOGI("device_occupancy: entered '%ls' but slot %u holds it -- immediate deny",
                        key.c_str(), static_cast<unsigned>(holder));
                DenyExit(local, key, holder);
                if (!g_laterExit.key.empty()) g_localWidget = w;  // the exit comes later; this is no new edge
                return;
            }
            g_localKey = key;
            if (s->role() == coop::net::Role::Host) {
                // The host arbitrates its own claim directly. A physical self-grant of the desk
                // supersedes an FSM-hold entry, reachable only when the host itself is the pinger
                // (otherwise the busy check above already denied).
                if (key == kDeskClaim) desk_fsm_hold::Clear();
                {
                    std::lock_guard<std::mutex> lk(claim_table::Mutex());
                    claim_table::Busy()[key] = mySlot;
                }
                if (s->connected()) SendClaim(s, key, mySlot, true);
                UE_LOGI("device_occupancy: HOST claimed '%ls'", key.c_str());
            } else if (mySlot != 0xFF && s->connected()) {
                SendClaim(s, key, mySlot, true);  // optimistic: stay in, host arbitrates
                UE_LOGI("device_occupancy: CLIENT claim '%ls' requested (slot %u, optimistic)",
                        key.c_str(), static_cast<unsigned>(mySlot));
            } else {
                g_pendingSend = true;  // slot unassigned / not connected yet -- retry above
            }
        }
    }
    g_localWidget = w;
}

void RegisterReleaseHold(ReleaseHoldFn fn) {
    if (!fn) return;
    for (ReleaseHoldFn f : g_releaseHolds)
        if (f == fn) return;
    g_releaseHolds.push_back(fn);
}

void RegisterClaimEnded(ClaimEndedFn fn) {
    if (!fn) return;
    for (ClaimEndedFn f : g_claimEnded)
        if (f == fn) return;
    g_claimEnded.push_back(fn);
}

bool LocalHolds(const wchar_t* key) {
    return !g_localKey.empty() && g_localKey == key;
}

std::wstring SatClaimKey(void* panel) {
    return panel && DS::EnsureResolved() ? ConsoleKey(DS::ClassifyDeviceActorClaimKey(panel)) : std::wstring();
}

void OnDisconnect() {
    desk_fsm_hold::ForgetAllDead();
    claim_table::Clear();
    if (!g_localKey.empty()) ClaimEnded(g_localKey);
    g_holdPending = false;
    g_localKey.clear();
    g_localWidget = nullptr;
    g_pendingSend = false;
    g_laterExit = LaterExit{};
    claim_deny_gate::ResetOnDisconnect();
    desk_fsm_hold::ResetOnDisconnect();
}

}  // namespace coop::device_occupancy
