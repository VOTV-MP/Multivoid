// coop/session/host_start.cpp -- see coop/session/host_start.h.

#include "coop/session/host_start.h"

#include "session_manager_internal.h"  // co-located: the action latch, QueueStart, the announcer, HostSessionConfig

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/end_reason.h"
#include "coop/net/ice_policy.h"
#include "coop/net/master_slots.h"
#include "coop/player/players_registry.h"
#include "coop/save/save_transfer.h"
#include "coop/session/shutdown.h"
#include "coop/text/utf8_codec.h"
#include "l10n/l10n.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/hot_path_guard.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/world_identity.h"
#include "ue_wrap/world/votv_lib.h"

#include <cstdint>
#include <exception>
#include <mutex>
#include <string>
#include <thread>

namespace coop::host_notice {

void Say(const std::string& text, session_manager::HostStatusKind kind) {
    UE_LOGI("host_notice: %s", text.c_str());
    session_manager::SetHostStatus(text, kind);
    // The hint is the game's own widget on the machine's own HUD: the game thread's, whichever thread said the outcome.
    const bool failed = kind == session_manager::HostStatusKind::Failed;
    ue_wrap::game_thread::Post([text, failed] {
        void* const local = coop::players::Registry::Get().Local();
        std::wstring wide;
        if (!local || !coop::text::FromUtf8Strict(text.data(), text.size(), &wide)) return;
        ue_wrap::votv_lib::AddHint(wide, failed ? 1 : 0, local);
    });
}

void SayCouldNotStart(const net::Refusal& r) {
    const auto& info = net::Describe(r.code);
    char text[512];
    if (r.detail.empty())
        l10n::Fmt(text, sizeof(text), l10n::T("Could not start multiplayer: [%1$s] %2$s"), info.id, l10n::T(info.text));
    else
        l10n::Fmt(text, sizeof(text), l10n::T("Could not start multiplayer: [%1$s] %2$s (%3$s)"), info.id, l10n::T(info.text),
                  r.detail.c_str());
    Say(text, session_manager::HostStatusKind::Failed);
}

void SayCancelled() {
    Say(l10n::T("Multiplayer cancelled: you left the world."), session_manager::HostStatusKind::Failed);
}

}  // namespace coop::host_notice

namespace coop::host_start {

namespace net = coop::net;
namespace lobby = coop::net::lobby;
namespace slots = coop::net::master_slots;
namespace sm = coop::session_manager;
namespace WI = ue_wrap::world_identity;

std::atomic<bool> g_listedState{true};
std::atomic<bool> g_hostIsDirect{false};

namespace {

std::mutex g_deferredMu;
DeferredAnnounce g_deferred;

std::string CouldNotStartBecause(const char* what) {
    char text[512];
    l10n::Fmt(text, sizeof(text), l10n::T("Could not start multiplayer: %s"), what);
    return text;
}

// What Session::Start would refuse is refused before the start is queued: the same verdict on the Config the start will take.
net::Refusal StartRefusal(const net::Config& cfg) {
    // OFFLINE: OnlineServicesRefusal joins IcePolicyRefusal here
    return net::IcePolicyRefusal(net::ResolveIcePolicy(), cfg);
}

void SayOpenPort(uint16_t port) {
    char text[160];
    l10n::Fmt(text, sizeof(text), l10n::T("Open port %u for friends outside your network."), static_cast<unsigned>(port));
    host_notice::Say(text);
}

}  // namespace

void ArmDeferredAnnounce(const std::string& masterUrl, const std::string& name, const std::string& world, bool locked,
                         int directPort) {
    std::lock_guard<std::mutex> lk(g_deferredMu);
    g_deferred = DeferredAnnounce{true, masterUrl, name, world, locked, directPort};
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

bool StartHostingWorld(const std::wstring& slot, const std::string& name, bool listed, bool locked, const std::string& password,
                       bool direct, bool announceHidden) {
    UE_ASSERT_GAME_THREAD("host_start::StartHostingWorld");
    using sm::internal::g_actionBusy;
    if (const net::Refusal r = sm::SubstrateRefusal(); r.code != net::EndReason::None) {
        UE_LOGW("host_start: refused -- [%s] %s (%s)", net::Describe(r.code).id, net::Describe(r.code).text, r.detail.c_str());
        host_notice::SayCouldNotStart(r);
        return false;
    }
    if (g_actionBusy.exchange(true)) {
        UE_LOGW("host_start: action busy -- the host start is ignored");
        return false;
    }
    coop::save_transfer::SetHostSlot(slot);
    const uint32_t generation = WI::Generation();
    const std::string world = coop::text::ToUtf8(slot);
    const std::string masterUrl = slots::Selected().url;
    const uint16_t port = sm::internal::PlayerListenPort();
    // The secret this session will require: empty unless `locked`. A lock with no secret is not announced: the padlock in the
    // browser is a promise, so with nothing to check the session is honestly open and the player is told.
    const std::string lobbyPw = locked ? password : std::string();
    if (locked && lobbyPw.empty()) {
        UE_LOGW("host_start: asked to host LOCKED with an EMPTY password -- hosting OPEN instead. A padlock nothing enforces is "
                "worse than no padlock: it tells the host they are protected.");
        host_notice::Say(l10n::T("No password is set, so this game is open to anyone."));
        locked = false;
    }

    // A DIRECT session the master is never told about: nothing leaves the machine, and the Config is built from the listen
    // port alone. The announce is stashed; the scoreboard's "Show in server browser" performs it if the host asks.
    if (direct && !listed && !announceHidden) {
        net::Config cfg;
        cfg.role = net::Role::Host;
        cfg.topology = net::Topology::LanDirect;
        cfg.port = port;
        cfg.lobbyPassword = lobbyPw;
        if (const net::Refusal r = StartRefusal(cfg); r.code != net::EndReason::None) {
            UE_LOGW("host_start: refused -- [%s] %s", net::Describe(r.code).id, r.detail.c_str());
            host_notice::SayCouldNotStart(r);
            g_actionBusy.store(false);
            return false;
        }
        g_listedState.store(false, std::memory_order_relaxed);
        g_hostIsDirect.store(true, std::memory_order_relaxed);
        ArmDeferredAnnounce(masterUrl, name, world, locked, static_cast<int>(port));
        sm::internal::QueueStart(cfg, generation);
        UE_LOGI("host_start: hosting DIRECT/HIDDEN '%s' port=%u -- NOT announced (the master is never told; the scoreboard's "
                "Show-in-browser tick announces it later if the host asks)", name.c_str(), static_cast<unsigned>(port));
        SayOpenPort(port);
        g_actionBusy.store(false);
        return true;
    }

    host_notice::Say(l10n::T("Starting multiplayer..."));
    std::thread([masterUrl, name, world, locked, listed, direct, lobbyPw, port, generation] {
        // An exception escaping a detached thread is std::terminate; the store(false) is outside the try so the latch clears on
        // every path.
        bool announced = false;
        try {
            if (coop::shutdown::IsShuttingDown()) { g_actionBusy.store(false); return; }
            const lobby::HostInfo info =
                sm::internal::Announcer().Host(masterUrl, name, world, locked, 8000, direct ? static_cast<int>(port) : 0);
            announced = info.ok;
            if (coop::shutdown::IsShuttingDown()) { g_actionBusy.store(false); return; }

            net::Config cfg = sm::internal::HostSessionConfig(info, direct, port);
            cfg.lobbyPassword = lobbyPw;
            if (info.ok && !listed) {
                // The env host's lobby is hidden: the master holds it and the browser never lists it.
                sm::internal::Announcer().SetListed(false);
                g_listedState.store(false, std::memory_order_relaxed);
                UE_LOGI("host_start: announced HIDDEN -- lobby=%s world='%s'", info.lobbyId.c_str(), world.c_str());
            } else if (!info.ok) {
                // The announce answered nothing: the fallback is a LanDirect listen, joinable by address.
                g_listedState.store(false, std::memory_order_relaxed);
                UE_LOGW("host_start: the announce failed (master '%s' unreachable) -- hosting by address on port %u",
                        slots::LogName(masterUrl).c_str(), static_cast<unsigned>(port));
                if (listed) host_notice::Say(l10n::T("Server list unreachable: hosting by address."), sm::HostStatusKind::Unlisted);
            } else {
                g_listedState.store(true, std::memory_order_relaxed);
                UE_LOGI("host_start: listed -- lobby=%s world='%s' (%s)", info.lobbyId.c_str(), world.c_str(),
                        direct ? "DIRECT" : "P2P");
                if (direct) SayOpenPort(port);
                else host_notice::Say(l10n::T("Listed: friends find you in Join a game."));
            }
            // Hiding a DIRECT lobby retracts it, so a Hide then Show cycle needs something to re-announce from. AUTO stays
            // un-hideable at host time: the master is a relay game's only rendezvous.
            g_hostIsDirect.store(listed && cfg.topology == net::Topology::LanDirect, std::memory_order_relaxed);
            if (listed && direct && info.ok) ArmDeferredAnnounce(masterUrl, name, world, locked, static_cast<int>(port));

            if (const net::Refusal r = StartRefusal(cfg); r.code != net::EndReason::None) {
                UE_LOGW("host_start: refused -- [%s] %s (%s)", net::Describe(r.code).id, net::Describe(r.code).text,
                        r.detail.c_str());
                host_notice::SayCouldNotStart(r);
                if (announced) sm::EndHostedLobby();   // the lobby it announced goes with the refused start
                g_actionBusy.store(false);
                return;
            }
            // Published LAST: the play loop takes the start on its next pass, and a write after the publish could land after
            // that and outlive a start the drain discards.
            sm::internal::QueueStart(cfg, generation);
        } catch (const std::exception& e) {
            UE_LOGW("host_start: worker exception -- host NOT started: %s", e.what());
            host_notice::Say(CouldNotStartBecause(e.what()), sm::HostStatusKind::Failed);
            if (announced && !coop::shutdown::IsShuttingDown()) sm::EndHostedLobby();
        }
        g_actionBusy.store(false);
    }).detach();
    return true;
}

}  // namespace coop::host_start

namespace coop::session_manager::internal {

uint16_t PlayerListenPort() {
    return static_cast<uint16_t>(::coop::config::ResolveInt(::coop::config_registry::rows::net_port));
}

// The Config a host starts with, chosen from the master's answer to its announce. Hosting never depends on a reachable master
// (MTA precedent: the server runs regardless of the master list), so all three ways start a session: DIRECT hosts a plain
// LanDirect UDP listen on `port` (announced with that port: the master records conn="direct" and the announce's source
// address, and /v1/join hands joiners "ip:port"); AUTO with the announce ok takes the master's P2P Config; AUTO with no answer
// falls back to a LanDirect listen on `port`.
net::Config HostSessionConfig(const net::lobby::HostInfo& info, bool direct, uint16_t port) {
    if (!direct && info.ok) return LobbyP2PConfig(net::Role::Host, info);
    // AUTO with no answer from the master falls back to a LanDirect listen, unconditionally: a joiner needs the host's `gen:`
    // identity to dial a P2P host, that identity is published by /v1/join alone, and nothing else writes net.host_identity, so
    // an unlisted P2P host is unreachable even with a healthy signaling server. LanDirect stays reachable with no master
    // alive, through the Join by address box that ships.
    net::Config cfg;
    cfg.role = net::Role::Host;
    cfg.topology = net::Topology::LanDirect;
    cfg.port = port;
    return cfg;
}

}  // namespace coop::session_manager::internal
