// coop/interactables/device_occupancy.cpp -- see coop/interactables/device_occupancy.h.

#include "coop/interactables/device_occupancy.h"

#include "coop/comms/peer_action_feed.h"  // the busy-notice chat line (AnnounceDirect)
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/interactables/atv_sync.h"  // IsOccupiedByOther -> ATV seating deny gate
#include "coop/interactables/desk_input_sync.h"  // PingActiveSlot, the desk FSM-hold
#include "coop/net/session.h"
#include "coop/net/wire_key_util.h"
#include "coop/player/players_registry.h"
#include "coop/player/puppet_events.h"   // AddLifeListener: a client pinger dead
#include "coop/player/remote_player.h"  // IsRagdollDisplayed: a client pinger knocked down
#include "coop/props/prop_sound.h"
#include "coop/session/net_pump.h"  // TickSerial: the aim memo's freshness clock

#include "ue_wrap/desk/device_screen.h"
#include "ue_wrap/devices/atv.h"          // EnsureResolved / IsAtv
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_mainplayer.h"  // ReadMainPlayerRagdollState: the host pinger knocked down
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/desk/dish.h"         // a SAT console named by its dish
#include "ue_wrap/desk/sat_console.h"  // the dish a SAT console's panel controls
#include "ue_wrap/facts/function_row.h"

#include <atomic>
#include <chrono>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace coop::device_occupancy {
namespace {

UE_FACT_FN(kRowUseInput, "device_occupancy", L"mainPlayer_C", L"InpActEvt_use_K2Node_InputActionEvent_41", Declared);
// The SAT terminal's own enter, which panel_SATconsole_C calls three frames after it enters the player's interface.
UE_FACT_FN(kRowConsoleEnter, "device_occupancy", L"ui_console_C", L"Enter", Declared);
constexpr int kTagConsoleEnter = 0x44434E45;  // 'DCNE'

namespace R  = ue_wrap::reflection;
namespace P  = ue_wrap::profile;
namespace DS = ue_wrap::device_screen;
namespace GT = ue_wrap::game_thread;
namespace sg = ue_wrap::script_gate;

using coop::net::WireKeyFromString;
using coop::net::StringFromWireKey;

std::atomic<coop::net::Session*> g_session{nullptr};

// The SAT console drill's red arm: every console claims the one key "sat", as before each had its own (a developer knob,
// off). Both places a claim key is made go through it, so the table never holds a per-console key while it is on.
std::wstring ConsoleKey(std::wstring key) {
    static const bool oneKey = coop::config::ResolveFlag(coop::config_registry::rows::sat_console_one_key);
    return oneKey && key.rfind(L"sat_", 0) == 0 ? std::wstring(L"sat") : key;
}

// The busy table: claim key to holding peer slot. On the host this is the authoritative
// arbitration table; on a client it is the host-broadcast mirror the deny gate reads. All
// access is game-thread serial (the pump tick, the feed drain, the observers); the mutex is
// defensive.
std::mutex g_mutex;
std::unordered_map<std::wstring, uint8_t> g_busy;

// The local claim edge state (game thread only). The widget is the active interface pointer
// last seen (the edge detector); the key is the claim we currently hold or requested (empty:
// none). The pending flag holds a claim that could not ship yet (slot unassigned, send
// refused), retried each tick and cleared by the falling edge so a stale claim never ships
// after exit.
void* g_localWidget = nullptr;
std::wstring g_localKey;
bool g_pendingSend = false;

// The deny-gate dispatch state (game thread only; a pre and post pair within one dispatch).
bool g_denyPending = false;
std::wstring g_denyKey;   // log + the busy-line cooldown key
uint8_t g_denyHolder = 0xFF;  // holder slot captured in PRE (drives the busy line's nick)
std::wstring g_denyName;      // the aimed unit's native object name captured in PRE
std::chrono::steady_clock::time_point g_lastDenySound{};
constexpr auto kDenyDebounce = std::chrono::milliseconds(300);  // press+release double-fire

// The aim memo (game thread only): the last use-press device classification. The individual
// unit is only knowable at the aim seam (several device families render one shared widget
// instance, so widget to owning unit is underivable at the force-exit surfaces), so capture
// the native name and key at every device aim, unconditionally, so the rising-edge and
// lost-race denies can name the unit the player just entered. A freshness bound limits
// staleness, in session ticks (five seconds of play), since the deny that reads it runs on a tick; a
// miss falls back to the claim-key text (cosmetic only).
std::wstring g_memoName;
std::wstring g_memoKey;
uint64_t g_memoLastTick = 0;
constexpr uint64_t kMemoFreshTicks = 300;

// The per-key busy-line cooldown: a masher keeps the deny click cadence but must not flood
// the chat feed (one line per device per few seconds).
std::wstring g_lastLineKey;
std::chrono::steady_clock::time_point g_lastLineTime{};
constexpr auto kLineCooldown = std::chrono::seconds(3);

// Push the local-only busy notice ("<nick> is using <device>"). Rides the feed's direct
// announce, ungated by the cosmetic peer-actions chat toggle: deny feedback is functional,
// since without it the deny is a bare click. An empty device name falls back to the claim
// key.
// A SAT console by the dish its panel controls, as its terminal's title names it; the ROOT console has none.
std::wstring SatConsoleName(void* panel) {
    void* dish = ue_wrap::sat_console::PanelDish(panel);
    const int32_t i = dish ? ue_wrap::dish::IndexOf(dish) : -1;
    return i >= 0 ? L"the SAT console " + ue_wrap::dish::TechName(i) : std::wstring(L"the ROOT SAT console");
}

void PushBusyLine(const std::wstring& key, const std::wstring& deviceName, uint8_t holder) {
    const auto now = std::chrono::steady_clock::now();
    if (key == g_lastLineKey && now - g_lastLineTime < kLineCooldown) return;
    g_lastLineKey = key;
    g_lastLineTime = now;
    // A SAT console's key is a hash: without the aimed panel's name the line says what it is.
    const std::wstring fallback = key.rfind(L"sat_", 0) == 0 ? std::wstring(L"a SAT console") : key;
    coop::peer_action_feed::AnnounceDirect(holder, coop::peer_action_feed::Action::UsingDevice,
                                           deviceName.empty() ? fallback : deviceName);
}

bool g_observersInstalled = false;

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

// The desk FSM-hold (host-authored). While a peer's ping state machine runs, the desk is
// functionally that peer's even after it physically dismounts (the machine keeps consuming
// the committed dots for tens of seconds), so the host keeps a real busy-table entry for
// the pinger, and every existing surface then does the work: the local immediate deny and
// force-exit, the arbitration's held-by deny, the dish aim's holder gate (a non-holder's aim
// never ships, so the presser's dots cannot be stomped mid-machine). The hold flag marks the
// entry as machine-authored: a physical grant of the desk clears it (the entry now belongs
// to the sitting player); a physical release mid-machine is re-asserted by the reconciler
// on the next tick. A pinger knocked down (a faint, a KO, a death) holds nothing for the rest of
// that run: its ragdoll left the desk as any exit does, and the machine runs on for the next player.
const wchar_t* const kDeskClaim = L"desk";
bool g_deskFsmHold = false;
uint8_t g_pingerDownSlot = 0xFF;  // the pinger latched down for the current ping run; cleared when no ping runs or another slot pings
std::chrono::steady_clock::time_point g_nextFsmHoldPoll{};
uint32_t g_reconcilePasses = 0;  // passes the host's reconcile has run (a drill's no-change point)

void SendClaim(coop::net::Session* s, const std::wstring& key, uint8_t slot, bool busy);  // fwd
uint8_t LocalSlot();                                                                     // fwd

// The clients that lie dead, recorded by the pose stream's death edge (puppet_events: a listener only records). The
// ragdoll bit leaves a death out (`isRagdoll && !dead`), so a client dying mid-ping is read from here. Cleared when
// its slot leaves, so the next occupant of the slot starts alive. Written by the life edge: a first pose raises one only
// when dead (a join mid-death), so a revive is the only other writer.
bool g_deadSlot[coop::players::kMaxPeers] = {};
void OnPuppetLife(uint8_t slot, bool alive) {
    if (slot >= coop::players::kMaxPeers) return;
    g_deadSlot[slot] = !alive;
    UE_LOGI("device_occupancy: slot %u %s (the pose stream's life edge)", static_cast<unsigned>(slot), alive ? "revived" : "died");
}

// HOST: the player of `slot` lies in its ragdoll or is dead. Read at the decision, inside the reconcile poll, which
// stays a poll: the ping attribution it runs on (PingActiveSlot) is itself polled off the desk machine's flag, so a
// faint that lands before that attribution does must still be seen, which an edge cannot give. What is read is state
// the announcements already wrote: a client's from its puppet, whose display the pose stream's ragdoll bit drives
// (RemotePlayer::IsRagdollDisplayed), and from the death edge recorded above; the host's from its own flags.
// ragdollMode announces the host's fall, and no watchable function announces its stand-up: the Blueprint dump of
// mainPlayer_C clears isRagdoll inside its ExecuteUbergraph, so a flag fed by that watch would stay down after a
// recovery.
bool PlayerDown(uint8_t slot) {
    if (slot == LocalSlot()) {
        void* local = coop::players::Registry::Get().Local();
        bool ragdoll = false, dead = false;
        return local && ue_wrap::engine::ReadMainPlayerRagdollState(local, ragdoll, dead) && (ragdoll || dead);
    }
    coop::RemotePlayer* rp = coop::players::Registry::Get().Puppet(slot);
    return (slot < coop::players::kMaxPeers && g_deadSlot[slot]) || (rp && rp->valid() && rp->IsRagdollDisplayed());
}

void ReconcileDeskFsmHold(coop::net::Session* s) {
    if (s->role() != coop::net::Role::Host || !s->connected()) return;
    const auto now = std::chrono::steady_clock::now();
    if (now < g_nextFsmHoldPoll) return;
    g_nextFsmHoldPoll = now + std::chrono::milliseconds(250);
    ++g_reconcilePasses;

    // The drill's red: a knocked-down pinger keeps the desk, as before the lane.
    static const bool s_pingerDownOff =
        coop::config::ResolveFlag(coop::config_registry::rows::occupancy_pinger_down_off);
    uint8_t pinger = coop::desk_input_sync::PingActiveSlot();
    if (pinger == 0xFF || pinger != g_pingerDownSlot) g_pingerDownSlot = 0xFF;
    if (pinger != 0xFF && g_pingerDownSlot == 0xFF && !s_pingerDownOff && PlayerDown(pinger)) {
        g_pingerDownSlot = pinger;
        UE_LOGI("device_occupancy: pinging slot %u is knocked down -- its ping holds the desk no longer",
                static_cast<unsigned>(pinger));
    }
    if (g_pingerDownSlot != 0xFF) pinger = 0xFF;  // the branch below frees a machine-held entry
    if (pinger != 0xFF) {
        bool inserted = false;
        {
            std::lock_guard<std::mutex> lk(g_mutex);
            auto it = g_busy.find(kDeskClaim);
            if (it == g_busy.end()) {
                g_busy[kDeskClaim] = pinger;
                inserted = true;
            }
            // Held by someone else: a physical holder won a race window; leave it (never force-exit
            // a sitting player from here).
        }
        if (inserted) {
            g_deskFsmHold = true;
            SendClaim(s, kDeskClaim, pinger, true);
            UE_LOGI("device_occupancy: desk FSM-hold asserted for pinging slot %u",
                    static_cast<unsigned>(pinger));
        }
    } else if (g_deskFsmHold) {
        // The ping ended (or its setter left) while our machine entry stands: release it. A
        // physical grant in between cleared the hold flag, so a sitting player's claim is never
        // torn down here.
        uint8_t held = 0xFF;
        {
            std::lock_guard<std::mutex> lk(g_mutex);
            auto it = g_busy.find(kDeskClaim);
            if (it != g_busy.end()) { held = it->second; g_busy.erase(it); }
        }
        g_deskFsmHold = false;
        if (held != 0xFF) {
            SendClaim(s, kDeskClaim, held, false);
            UE_LOGI("device_occupancy: desk FSM-hold released (ping ended, slot %u)",
                    static_cast<unsigned>(held));
        }
    }
}

uint8_t LocalSlot() {
    return coop::players::Registry::Get().LocalPeerId();
}

bool BusyByOther(const std::wstring& key, uint8_t mySlot, uint8_t* holder) {
    std::lock_guard<std::mutex> lk(g_mutex);
    auto it = g_busy.find(key);
    if (it == g_busy.end()) return false;
    if (holder) *holder = it->second;
    return it->second != mySlot;
}

void SendClaim(coop::net::Session* s, const std::wstring& key, uint8_t slot, bool busy) {
    coop::net::DeviceClaimPayload p{};
    WireKeyFromString(key, p.key);
    p.slot = slot;
    p.busy = busy ? 1 : 0;
    if (s->role() == coop::net::Role::Host) {
        s->SendReliable(coop::net::ReliableKind::DeviceClaim, &p, sizeof(p));  // broadcast
    } else {
        s->SendReliableToSlot(0, coop::net::ReliableKind::DeviceClaim, &p, sizeof(p));
    }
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
    const bool fresh = !g_memoKey.empty() && g_memoKey == key &&
                       coop::net_pump::TickSerial() <= g_memoLastTick;
    PushBusyLine(key, fresh ? g_memoName : std::wstring(), holder);
}

// Whether a press at `aimed` would open the device's screen. The signal desk (analogDScreenTest_C, the "desk" claim) is
// one actor for every console on it, and only its coordinates button (`button_coords`) enters the screen: its
// actionOptionIndex compares the pressed component with each button. Its other buttons -- the import and export, the
// processing and analyzer controls -- are plain presses, so they stay usable while another player is in the
// coordinates view. Every other device is entered by any press on it. Game thread.
bool PressOpensScreen(void* self, void* aimed, const std::wstring& key) {
    if (key != kDeskClaim) return true;
    static int32_t s_offLookComp = -2, s_offCoords = -2;
    if (s_offLookComp == -2) s_offLookComp = R::FindPropertyOffset(R::ClassOf(self), L"lookAtComponent");
    if (s_offCoords == -2) s_offCoords = R::FindPropertyOffset(R::ClassOf(aimed), L"button_coords");
    if (s_offLookComp < 0 || s_offCoords < 0) return true;  // unread: the whole desk stays guarded, as before
    void* const pressed = *reinterpret_cast<void* const*>(static_cast<const uint8_t*>(self) + s_offLookComp);
    void* const coords = *reinterpret_cast<void* const*>(static_cast<const uint8_t*>(aimed) + s_offCoords);
    return pressed && pressed == coords;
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

// The use-input deny gate (pre clears the aim, post restores). Both roles: any peer aiming
// the use key at a device the wire says another peer holds gets the native chain no-opped
// and the deny click. The door's discipline: leak-restore first in pre (a faulted dispatch
// skips post), restore first on every post path.

void OnUseInputPre(void* self, void*, void*) {
    if (DS::HasClearedAim()) DS::RestoreAim();  // leak-heal
    if (!self) return;
    auto* s = g_session.load(std::memory_order_acquire);
    if (!s || !s->connected()) return;

    // Only the local player processes input (puppets are unpossessed), so `self` is the local
    // pawn by construction.
    void* aimed = ue_wrap::engine::ReadMainPlayerLookAtActor(self);
    if (!aimed) return;

    // The ATV occupancy gate: if another peer is already seated on this ATV, deny seating.
    if (ue_wrap::atv::EnsureResolved() && ue_wrap::atv::IsAtv(aimed)) {
        uint8_t holder = 0xFF;
        if (coop::atv_sync::IsOccupiedByOther(aimed, &holder)) {
            g_memoName = L"the ATV";
            g_memoKey = L"atv";
            g_memoLastTick = coop::net_pump::TickSerial() + kMemoFreshTicks;
            if (DS::ClearAimForDispatch(self)) {
                g_denyPending = true;
                g_denyKey = L"atv";
                g_denyHolder = holder;
                g_denyName = L"the ATV";
            }
            return;
        }
    }

    if (!DS::EnsureResolved()) return;
    const std::wstring key = ConsoleKey(DS::ClassifyDeviceActorClaimKey(aimed));
    if (key.empty()) return;  // not aiming at an enterable device
    // The aim memo is written unconditionally, before the busy check: the rising-edge and
    // lost-race denies see the table free at this press, so a deny-gated write would leave
    // exactly those surfaces nameless.
    g_memoName = key.rfind(L"sat_", 0) == 0 ? SatConsoleName(aimed) : R::ToString(R::NameOf(aimed));
    g_memoKey = key;
    g_memoLastTick = coop::net_pump::TickSerial() + kMemoFreshTicks;
    uint8_t holder = 0xFF;
    if (!BusyByOther(key, LocalSlot(), &holder)) return;  // free or our own
    if (!PressOpensScreen(self, aimed, key)) return;  // a desk button beside the screen: a plain press
    if (DS::ClearAimForDispatch(self)) {
        g_denyPending = true;
        g_denyKey = key;
        g_denyHolder = holder;
        g_denyName = g_memoName;
    }
}

void OnUseInputPost(void* self, void*, void*) {
    // Restore first: every exit path must leave the aim fields intact.
    if (DS::HasClearedAim()) DS::RestoreAim();
    if (!g_denyPending) return;
    g_denyPending = false;
    const auto now = std::chrono::steady_clock::now();
    if (now - g_lastDenySound < kDenyDebounce) return;  // press+release = one click
    g_lastDenySound = now;
    UE_LOGI("device_occupancy: DENIED E at busy device '%ls' ('%ls' held by slot %u)",
            g_denyKey.c_str(), g_denyName.c_str(), static_cast<unsigned>(g_denyHolder));
    if (self) coop::prop_sound::PlayDenyClick(self);
    PushBusyLine(g_denyKey, g_denyName, g_denyHolder);
}

void InstallObservers() {
    if (g_observersInstalled) return;
    void* playerCls = R::FindClass(P::name::MainPlayerClass);
    if (!playerCls) return;  // retry until mainPlayer_C loads
    const ue_wrap::facts::Resolved fn = ue_wrap::facts::Resolve(kRowUseInput);
    if (!fn) {
        UE_LOGW("device_occupancy: InpActEvt_use UFunction not found -- busy devices "
                "cannot be denied on this peer");
        g_observersInstalled = true;  // don't retry forever
        return;
    }
    if (!GT::RegisterPreObserver(fn, &OnUseInputPre)) {
        UE_LOGW("device_occupancy: InpActEvt_use PRE observer register failed");
        return;
    }
    if (!GT::RegisterPostObserver(fn, &OnUseInputPost)) {
        UE_LOGW("device_occupancy: InpActEvt_use POST observer register failed");
        return;
    }
    g_observersInstalled = true;
    UE_LOGI("device_occupancy: InpActEvt_use PRE+POST deny gate installed (both roles)");
}

}  // namespace

void Install(coop::net::Session* session) {
    g_session.store(session, std::memory_order_release);
    InstallObservers();
    WatchConsoleEnter();
    if (!coop::puppet_events::AddLifeListener(&OnPuppetLife))
        UE_LOGW("device_occupancy: the life listener list is full -- a client that dies mid-ping keeps the desk");
}

void Tick() {
    auto* s = g_session.load(std::memory_order_acquire);
    if (!s || !s->running()) return;
    // The desk FSM-hold reconciler runs regardless of the widget layer (a remote ping needs no
    // local screen resolved).
    ReconcileDeskFsmHold(s);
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
                std::lock_guard<std::mutex> lk(g_mutex);
                g_busy.erase(g_localKey);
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
                std::lock_guard<std::mutex> lk(g_mutex);
                g_busy.erase(g_localKey);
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
                if (key == kDeskClaim) g_deskFsmHold = false;
                {
                    std::lock_guard<std::mutex> lk(g_mutex);
                    g_busy[key] = mySlot;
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

void OnReliable(const coop::net::DeviceClaimPayload& p, uint8_t senderSlot) {
    auto* s = g_session.load(std::memory_order_acquire);
    if (!s) return;
    const std::wstring key = StringFromWireKey(p.key);
    if (key.empty()) return;
    if (p.busy != 0 && p.busy != 1) return;

    if (s->role() == coop::net::Role::Host) {
        // Arbitration. Trust the transport sender slot, not the payload slot (a client cannot claim
        // on another's behalf).
        if (senderSlot < 1 || senderSlot >= coop::net::kMaxPeers) {
            UE_LOGW("device_occupancy: claim from invalid senderSlot=%u -- dropping",
                    static_cast<unsigned>(senderSlot));
            return;
        }
        if (p.busy) {
            uint8_t cur = 0xFF;
            bool free = true;
            {
                std::lock_guard<std::mutex> lk(g_mutex);
                auto it = g_busy.find(key);
                if (it != g_busy.end()) { cur = it->second; free = false; }
                if (free || cur == senderSlot) g_busy[key] = senderSlot;
            }
            if (free || cur == senderSlot) {
                // A physical grant of the desk supersedes an FSM-hold entry (the pinger sat back
                // down): the entry is theirs now.
                if (g_deskFsmHold && key == kDeskClaim) g_deskFsmHold = false;
                UE_LOGI("device_occupancy: HOST grants '%ls' to slot %u",
                        key.c_str(), static_cast<unsigned>(senderSlot));
                SendClaim(s, key, senderSlot, true);  // broadcast the verdict (acks the winner)
            } else {
                // Held by someone else: a point-to-point loss notice to the requester only (the
                // table is unchanged for everyone else).
                UE_LOGI("device_occupancy: HOST denies '%ls' to slot %u (held by %u)",
                        key.c_str(), static_cast<unsigned>(senderSlot),
                        static_cast<unsigned>(cur));
                coop::net::DeviceClaimPayload reply{};
                WireKeyFromString(key, reply.key);
                reply.slot = cur;
                reply.busy = 1;
                s->SendReliableToSlot(senderSlot, coop::net::ReliableKind::DeviceClaim,
                                      &reply, sizeof(reply));
            }
        } else {
            bool held = false;
            {
                std::lock_guard<std::mutex> lk(g_mutex);
                auto it = g_busy.find(key);
                if (it != g_busy.end() && it->second == senderSlot) {
                    g_busy.erase(it);
                    held = true;
                }
            }
            if (held) {
                UE_LOGI("device_occupancy: slot %u released '%ls'",
                        static_cast<unsigned>(senderSlot), key.c_str());
                SendClaim(s, key, senderSlot, false);  // broadcast the release
            }
        }
        return;
    }

    // The client mirrors the host's verdicts. Trust-gated to the host (slot 0): claims are never
    // client-relayed, so any other sender is bogus.
    if (senderSlot != 0) {
        UE_LOGW("device_occupancy: DeviceClaim from non-host senderSlot=%u -- dropping",
                static_cast<unsigned>(senderSlot));
        return;
    }
    const uint8_t mySlot = LocalSlot();
    if (p.busy) {
        {
            std::lock_guard<std::mutex> lk(g_mutex);
            g_busy[key] = p.slot;
        }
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
    } else {
        std::lock_guard<std::mutex> lk(g_mutex);
        auto it = g_busy.find(key);
        if (it != g_busy.end() && it->second == p.slot) g_busy.erase(it);
    }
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

uint8_t HolderOf(const wchar_t* key) {
    std::lock_guard<std::mutex> lk(g_mutex);
    auto it = g_busy.find(key);
    return it == g_busy.end() ? 0xFF : it->second;
}

std::wstring SatClaimKey(void* panel) {
    return panel && DS::EnsureResolved() ? ConsoleKey(DS::ClassifyDeviceActorClaimKey(panel)) : std::wstring();
}

bool KnockedDown(uint8_t slot) { return PlayerDown(slot); }

uint32_t ReconcilePasses() { return g_reconcilePasses; }

void QueueConnectBroadcastForSlot(int peerSlot) {
    auto* s = g_session.load(std::memory_order_acquire);
    if (!s || s->role() != coop::net::Role::Host) return;
    std::vector<std::pair<std::wstring, uint8_t>> items;
    {
        std::lock_guard<std::mutex> lk(g_mutex);
        items.reserve(g_busy.size());
        for (auto& kv : g_busy) items.emplace_back(kv.first, kv.second);
    }
    for (auto& it : items) {
        coop::net::DeviceClaimPayload p{};
        WireKeyFromString(it.first, p.key);
        p.slot = it.second;
        p.busy = 1;
        s->SendReliableToSlot(peerSlot, coop::net::ReliableKind::DeviceClaim, &p, sizeof(p));
    }
    if (!items.empty())
        UE_LOGI("device_occupancy: connect-snapshot -- %zu live claim(s) to slot %d",
                items.size(), peerSlot);
}

void OnDisconnectForSlot(int slot) {
    auto* s = g_session.load(std::memory_order_acquire);
    if (slot >= 0 && slot < coop::players::kMaxPeers) g_deadSlot[slot] = false;
    std::vector<std::wstring> dropped;
    {
        std::lock_guard<std::mutex> lk(g_mutex);
        for (auto it = g_busy.begin(); it != g_busy.end();) {
            if (it->second == static_cast<uint8_t>(slot)) {
                dropped.push_back(it->first);
                it = g_busy.erase(it);
            } else {
                ++it;
            }
        }
    }
    if (dropped.empty()) return;
    UE_LOGI("device_occupancy: slot %d left -- released %zu claim(s)", slot, dropped.size());
    if (s && s->role() == coop::net::Role::Host && s->connected()) {
        for (auto& key : dropped) SendClaim(s, key, static_cast<uint8_t>(slot), false);
    }
}

void OnDisconnect() {
    for (bool& dead : g_deadSlot) dead = false;
    {
        std::lock_guard<std::mutex> lk(g_mutex);
        g_busy.clear();
    }
    if (!g_localKey.empty()) ClaimEnded(g_localKey);
    g_holdPending = false;
    g_localKey.clear();
    g_localWidget = nullptr;
    g_pendingSend = false;
    g_denyPending = false;
    g_laterExit = LaterExit{};
    g_denyHolder = 0xFF;
    g_denyName.clear();
    g_memoName.clear();      // busy-notice aim memo (session-end full teardown)
    g_memoKey.clear();
    g_memoLastTick = 0;
    g_lastLineKey.clear();
    g_lastLineTime = {};
    g_deskFsmHold = false;
    g_nextFsmHoldPoll = {};
}

}  // namespace coop::device_occupancy
