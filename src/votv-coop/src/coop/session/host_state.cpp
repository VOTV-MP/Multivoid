// coop/session/host_state.cpp -- see coop/session/host_state.h.

#include "coop/session/host_state.h"

#include "coop/net/announce_facts.h"
#include "coop/net/end_reason.h"
#include "coop/net/master_slots.h"
#include "coop/player/players_registry.h"
#include "coop/props/prop_key_index.h"
#include "coop/session/shutdown.h"
#include "coop/text/utf8_codec.h"
#include "l10n/l10n.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/save_slots_screen.h"
#include "ue_wrap/world/votv_lib.h"

#include <exception>
#include <mutex>
#include <thread>

namespace coop::host_state {

namespace lobby = coop::net::lobby;
std::atomic<bool> g_actionBusy{false};
std::atomic<bool> g_listedState{true};
std::atomic<bool> g_hostIsDirect{false};

namespace {


// One queued session start (last action wins until the harness consumes it).
std::mutex g_pendMu;
bool g_hasPending = false;
net::Config g_pending;
uint32_t g_pendingGeneration = 0;   // the world a host start was made for; 0 = a client start, no check

std::mutex g_deferredMu;
DeferredAnnounce g_deferred;

// Serialises listing transitions: every branch either blocks (Announcer::Host is up to four POSTs of 8 s each; Stop joins the
// heartbeat thread and POSTs /v1/leave) or depends on Announcer().active(). The branch is decided inside the worker under this
// mutex, so an un-tick followed by a re-tick sees the state the retract actually left.
std::mutex g_listingMu;

}  // namespace

// Leaked process-lifetime singleton: no thread join runs at static destruction or DLL unload (coop/session/shutdown.h forbids
// join-from-teardown, a loader-lock deadlock), and the detached HTTP workers' captures stay valid for the process life.
lobby::LobbyAnnouncer& Announcer() { static auto* a = new lobby::LobbyAnnouncer(); return *a; }

net::Refusal SubstrateRefusal() {
    // The script gate arms at boot or never, and the key index installs on the first game-thread task after it (harness::Start),
    // so both answers are in before any action can run.
    if (!ue_wrap::script_gate::IsInstalled())
        return {net::EndReason::ScriptHooksUnavailable, "the script loop could not be hooked"};
    if (coop::prop_key_index::Unavailable())
        return {net::EndReason::ScriptHooksUnavailable, "the prop key watches were refused"};
    return {};
}

void QueueStart(const net::Config& cfg, uint32_t worldGeneration) {
    std::lock_guard<std::mutex> lk(g_pendMu);
    g_pending = cfg;
    g_pendingGeneration = worldGeneration;
    g_hasPending = true;
}

bool TakePendingStart(net::Config& out, uint32_t* worldGeneration) {
    std::lock_guard<std::mutex> lk(g_pendMu);
    if (!g_hasPending) return false;
    out = g_pending;
    if (worldGeneration) *worldGeneration = g_pendingGeneration;
    g_hasPending = false;
    return true;
}

void ArmDeferredAnnounce(const std::string& name, const std::string& world, bool locked, int directPort) {
    std::lock_guard<std::mutex> lk(g_deferredMu);
    g_deferred = DeferredAnnounce{true, name, world, locked, directPort};
}

void DisarmDeferredAnnounce() {
    std::lock_guard<std::mutex> lk(g_deferredMu);
    g_deferred.armed = false;
}

bool PeekDeferredAnnounce(DeferredAnnounce& out) {
    std::lock_guard<std::mutex> lk(g_deferredMu);
    if (!g_deferred.armed) return false;
    out = g_deferred;
    return true;
}

void SetListed(bool listed) {
    g_listedState.store(listed, std::memory_order_relaxed);  // the UI mirror, immediately
    // Everything else on a worker: the Players page calls this on the game thread, and lobby_announcer.h says Stop() must not run
    // there.
    std::thread([listed] {
        if (coop::shutdown::IsShuttingDown()) return;
        std::lock_guard<std::mutex> lk(g_listingMu);
        try {
            // Show: if nothing was ever announced (a hidden DIRECT host), the tick is the announce; there is no record for
            // /v1/visibility to flip.
            if (listed && !Announcer().active()) {
                DeferredAnnounce d;
                if (!PeekDeferredAnnounce(d)) {
                    UE_LOGW("host_state: Show ticked but nothing is armed to announce -- no lobby is being hosted");
                    return;
                }
                // The master chosen now, never the one armed with: the switch or the tab may have changed since.
                const lobby::HostInfo info =
                    Announcer().Host(coop::net::master_slots::Selected().url, d.name, d.world, d.locked, /*listed=*/true, 8000, d.directPort);
                if (!info.ok && info.servicesOff) {
                    UE_LOGW("host_state: deferred announce not made -- online services are off -- the lobby stays hidden and "
                            "joinable by IP");
                    g_listedState.store(false, std::memory_order_relaxed);
                    coop::host_notice::Say(l10n::T(coop::net::Describe(coop::net::EndReason::OnlineServicesOff).text));
                    return;
                }
                if (!info.ok) {
                    UE_LOGW("host_state: deferred announce FAILED (master unreachable) -- the lobby stays hidden and joinable by IP");
                    g_listedState.store(false, std::memory_order_relaxed);
                    coop::host_notice::Say(l10n::T("Could not list the game -- the server list is unreachable. "
                                                   "Friends can still use Join by address."));
                    return;
                }
                UE_LOGI("host_state: deferred announce done -- lobby=%s is now listed (the master learns this host's address at "
                        "THIS moment, not at host time)", lobby::LogId(info.lobbyId, true).c_str());
                return;
            }

            // Hide: /v1/visibility clears a flag while the heartbeat keeps the record, address included, refreshed every 30 s.
            // A DIRECT lobby is retracted instead and re-armed for a later Show; a P2P lobby cannot be, since the master is its
            // only rendezvous, and the flag is the honest limit there.
            if (!listed && g_hostIsDirect.load(std::memory_order_relaxed) && Announcer().active()) {
                DeferredAnnounce d;
                const bool rearm = PeekDeferredAnnounce(d);
                Announcer().Stop();       // POST /v1/leave + stop the heartbeat: record GOES
                if (rearm) ArmDeferredAnnounce(d.name, d.world, d.locked, d.directPort);
                UE_LOGI("host_state: DIRECT lobby retracted (/v1/leave) -- the master no longer holds a record for it%s",
                        rearm ? "; re-armed for a later Show" : "");
                return;
            }

            Announcer().SetListed(listed);
        } catch (const std::exception& e) {
            UE_LOGW("host_state: listing transition worker exception: %s", e.what());
        }
    }).detach();
}

bool ListedState() { return g_listedState.load(std::memory_order_relaxed); }

void EndHostedLobby() {
    // Beside a Players page Show or Hide worker, which holds this for its blocking Host or Stop: the end waits for it, so a Show
    // finishing after the end cannot re-create a lobby for a session that is over.
    std::lock_guard<std::mutex> lk(g_listingMu);
    g_listedState.store(true, std::memory_order_relaxed);  // back to the no-lobby default
    g_hostIsDirect.store(false, std::memory_order_relaxed);
    DisarmDeferredAnnounce();  // the lobby is over; a stale deferral must not outlive it and re-announce a world nobody hosts
    Announcer().Stop();  // POST /v1/leave + stop the heartbeat thread (kills the listing)
    coop::net::announce_facts::EndHosting();  // after the last beat: the next hosting starts from an empty snapshot
    UE_LOGI("host_state: EndHostedLobby -- lobby retired (/leave + heartbeat stopped)");
}

}  // namespace coop::host_state

namespace coop::host_notice {

namespace {
std::atomic<WindowSink> g_windowSink{nullptr};
std::mutex g_saidMu;
Said g_said;   // guarded by g_saidMu
}  // namespace

void SetWindowSink(WindowSink paint) { g_windowSink.store(paint, std::memory_order_release); }

Said SaidSoFar() {
    std::lock_guard<std::mutex> lk(g_saidMu);
    return g_said;
}

void Say(const std::string& text, host_state::HostStatusKind kind) {
    UE_LOGI("host_notice: %s", text.c_str());
    {
        std::lock_guard<std::mutex> lk(g_saidMu);
        if (kind == host_state::HostStatusKind::Failed) {
            ++g_said.failed;
            g_said.lastFailed = text;
        } else if (kind == host_state::HostStatusKind::Unlisted) {
            ++g_said.unlisted;
        }
    }
    // The window and the hint are the game thread's, whichever thread said the outcome.
    const bool failed = kind == host_state::HostStatusKind::Failed;
    ue_wrap::game_thread::Post([text, failed] {
        // While the host window is open the outcome is read on its status line, where the player is looking.
        if (const WindowSink paint = g_windowSink.load(std::memory_order_acquire); paint && paint(text, failed)) return;
        // The hint's world context is the local player in a world and the Start game screen at the main menu, where no player
        // exists: the game's own slot-screen hints ("Could not load the slot") reach its hint feed from that screen.
        void* const local = coop::players::Registry::Get().Local();
        void* const context = local ? local : ue_wrap::save_slots_screen::MainMenuScreen();
        std::wstring wide;
        if (!context || !coop::text::FromUtf8Strict(text.data(), text.size(), &wide)) return;
        ue_wrap::votv_lib::AddHint(wide, failed ? 1 : 0, context);
    });
}

std::string CouldNotStartText(const net::Refusal& r) {
    const auto& info = net::Describe(r.code);
    char text[512];
    if (r.detail.empty())
        l10n::Fmt(text, sizeof(text), l10n::T("Could not start multiplayer: [%1$s] %2$s"), info.id, l10n::T(info.text));
    else
        l10n::Fmt(text, sizeof(text), l10n::T("Could not start multiplayer: [%1$s] %2$s (%3$s)"), info.id, l10n::T(info.text),
                  r.detail.c_str());
    return text;
}

void SayCouldNotStart(const net::Refusal& r) { Say(CouldNotStartText(r), host_state::HostStatusKind::Failed); }

void SayCancelled() {
    Say(l10n::T("Multiplayer cancelled: you left the world."), host_state::HostStatusKind::Failed);
}

}  // namespace coop::host_notice
