// coop/session/host_start.cpp -- see coop/session/host_start.h.

#include "coop/session/host_start.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/world_kind_probe.h"   // its census of the world's actors at the host start
#include "coop/net/end_reason.h"
#include "coop/net/ice_policy.h"
#include "coop/net/master_slots.h"
#include "coop/save/save_transfer.h"
#include "coop/session/shutdown.h"
#include "coop/text/utf8_codec.h"
#include "l10n/l10n.h"
#include "ue_wrap/core/hot_path_guard.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/world_identity.h"

#include <cstdint>
#include <exception>
#include <mutex>
#include <string>
#include <thread>

namespace coop::host_start {

namespace net = coop::net;
namespace lobby = coop::net::lobby;
namespace slots = coop::net::master_slots;
namespace hs = coop::host_state;
namespace WI = ue_wrap::world_identity;

namespace {

std::string CouldNotStartBecause(const char* what) {
    char text[512];
    l10n::Fmt(text, sizeof(text), l10n::T("Could not start multiplayer: %s"), what);
    return text;
}

// What Session::Start would refuse is refused before the start is queued: the same verdict on the Config the start will take.
net::Refusal StartRefusal(const net::Config& cfg) {
    if (const net::Refusal r = net::OnlineServicesRefusal(cfg); r.code != net::EndReason::None) return r;
    return net::IcePolicyRefusal(net::ResolveIcePolicy(), cfg);
}

void SayOpenPort(uint16_t port) {
    char text[160];
    l10n::Fmt(text, sizeof(text), l10n::T("Open port %u for friends outside your network."), static_cast<unsigned>(port));
    host_notice::Say(text);
}

}  // namespace

net::Refusal PreArmRefusal(bool direct, bool listed) {
    UE_ASSERT_GAME_THREAD("host_start::PreArmRefusal");
    if (const net::Refusal r = hs::SubstrateRefusal(); r.code != net::EndReason::None) return r;
    // An Automatic host, or a listed Open port host, asks our master: refused here while online services are off and the chosen
    // master is the Public one. An unlisted Open port host contacts nobody and is never refused.
    if ((!direct || listed) && slots::ServicesOffFor(slots::Selected().url)) return {net::EndReason::OnlineServicesOff, {}};
    net::Config cfg;
    cfg.role = net::Role::Host;
    cfg.topology = direct ? net::Topology::LanDirect : net::Topology::P2P;
    const net::IcePolicy policy = net::ResolveIcePolicy();
    return policy.readable ? net::Refusal{} : net::IcePolicyRefusal(policy, cfg);
}

namespace {

// The start once the one-action latch is the caller's: released on every path, here or by the worker that takes it over.
bool StartLatched(const std::wstring& slot, const std::string& name, bool listed, bool locked, const std::string& password,
                  bool direct, bool announceHidden) {
    using hs::g_actionBusy;
    coop::dev::world_kind_probe::CensusIfOn("at the host session start");
    coop::save_transfer::SetHostSlot(slot);
    const uint32_t generation = WI::Generation();
    const std::string world = coop::text::ToUtf8(slot);
    const std::string masterUrl = slots::Selected().url;
    const uint16_t port = PlayerListenPort();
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
    // port alone. The announce is stashed; the Players page's "Show in server browser" performs it if the host asks.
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
        hs::g_listedState.store(false, std::memory_order_relaxed);
        hs::g_hostIsDirect.store(true, std::memory_order_relaxed);
        hs::ArmDeferredAnnounce(name, world, locked, static_cast<int>(port));
        hs::QueueStart(cfg, generation);
        UE_LOGI("host_start: hosting DIRECT/HIDDEN '%s' port=%u -- NOT announced (the master is never told; the Players page's "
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
        const auto failed = [&announced](const char* what) {
            UE_LOGW("host_start: worker exception -- host NOT started: %s", what);
            host_notice::Say(CouldNotStartBecause(what), hs::HostStatusKind::Failed);
            if (announced) hs::EndHostedLobby();
        };
        try {
            if (coop::shutdown::IsShuttingDown()) { g_actionBusy.store(false); return; }
            const lobby::HostInfo info =
                hs::Announcer().Host(masterUrl, name, world, locked, listed, 8000, direct ? static_cast<int>(port) : 0);
            announced = info.ok;
            if (coop::shutdown::IsShuttingDown()) {
                // The lobby the announce just made is withdrawn with the process, not left to the master's timeout.
                if (announced) hs::EndHostedLobby();
                g_actionBusy.store(false);
                return;
            }

            net::Config cfg = HostSessionConfig(info, direct, port, slots::OriginOf(masterUrl));
            cfg.lobbyPassword = lobbyPw;
            if (info.ok && !listed) {
                // The lobby is CREATED hidden: the master holds it, the browser never lists it, and its id is never joined.
                hs::g_listedState.store(false, std::memory_order_relaxed);
                UE_LOGI("host_start: announced HIDDEN -- lobby=%s world='%s'", lobby::LogId(info.lobbyId, false).c_str(),
                        world.c_str());
            } else if (!info.ok) {
                // The announce answered nothing: the fallback is a LanDirect listen, joinable by address.
                hs::g_listedState.store(false, std::memory_order_relaxed);
                UE_LOGW("host_start: the announce failed (master '%s' unreachable) -- hosting by address on port %u",
                        slots::LogName(masterUrl).c_str(), static_cast<unsigned>(port));
                if (info.servicesOff)
                    host_notice::Say(l10n::T(net::Describe(net::EndReason::OnlineServicesOff).text), hs::HostStatusKind::Unlisted);
                else if (listed)
                    host_notice::Say(l10n::T("Server list unreachable: hosting by address."), hs::HostStatusKind::Unlisted);
            } else {
                hs::g_listedState.store(true, std::memory_order_relaxed);
                UE_LOGI("host_start: listed -- lobby=%s world='%s' (%s)", lobby::LogId(info.lobbyId, true).c_str(), world.c_str(),
                        direct ? "DIRECT" : "P2P");
                if (direct) SayOpenPort(port);
                else host_notice::Say(l10n::T("Listed: friends find you in Join a game."));
            }
            // Hiding a DIRECT lobby retracts it, so a Hide then Show cycle needs something to re-announce from. AUTO stays
            // un-hideable at host time: the master is a relay game's only rendezvous.
            hs::g_hostIsDirect.store(listed && cfg.topology == net::Topology::LanDirect, std::memory_order_relaxed);
            // A listed Open port host whose announce online services refused is armed too: turning them on and ticking Show
            // then lists it.
            if (listed && direct && (info.ok || info.servicesOff)) hs::ArmDeferredAnnounce(name, world, locked, static_cast<int>(port));

            if (const net::Refusal r = StartRefusal(cfg); r.code != net::EndReason::None) {
                UE_LOGW("host_start: refused -- [%s] %s (%s)", net::Describe(r.code).id, net::Describe(r.code).text,
                        r.detail.c_str());
                host_notice::SayCouldNotStart(r);
                // The lobby it announced goes with the refused start, and the listing mirrors the branches above set return to
                // the no-lobby values even when nothing was announced (EndHostedLobby is a no-op for the announcer then).
                hs::EndHostedLobby();
                g_actionBusy.store(false);
                return;
            }
            // Published LAST: the play loop takes the start on its next pass, and a write after the publish could land after
            // that and outlive a start the drain discards.
            hs::QueueStart(cfg, generation);
        } catch (const std::exception& e) {
            failed(e.what());
        } catch (...) {
            failed("an unknown error");
        }
        g_actionBusy.store(false);
    }).detach();
    return true;
}

}  // namespace

bool StartHostingWorld(const std::wstring& slot, const std::string& name, bool listed, bool locked, const std::string& password,
                       bool direct, bool announceHidden) {
    UE_ASSERT_GAME_THREAD("host_start::StartHostingWorld");
    if (const net::Refusal r = hs::SubstrateRefusal(); r.code != net::EndReason::None) {
        UE_LOGW("host_start: refused -- [%s] %s (%s)", net::Describe(r.code).id, net::Describe(r.code).text, r.detail.c_str());
        host_notice::SayCouldNotStart(r);
        return false;
    }
    if (hs::g_actionBusy.exchange(true)) {
        UE_LOGW("host_start: action busy -- the host start is ignored");
        host_notice::Say(l10n::T("Could not start multiplayer: another host action is still running."),
                         hs::HostStatusKind::Failed);
        return false;
    }
    // A throw before the worker owns the latch (the worker's thread could not be made, an allocation failed) would leave every
    // host and join "busy" for the process's life: the latch is released here, and the player told.
    const auto failed = [](const char* what) {
        hs::g_actionBusy.store(false);
        UE_LOGW("host_start: the start threw -- host NOT started: %s", what);
        host_notice::Say(CouldNotStartBecause(what), hs::HostStatusKind::Failed);
        return false;
    };
    try {
        return StartLatched(slot, name, listed, locked, password, direct, announceHidden);
    } catch (const std::exception& e) {
        return failed(e.what());
    } catch (...) {
        return failed("an unknown error");
    }
}

uint16_t PlayerListenPort() {
    return static_cast<uint16_t>(::coop::config::ResolveInt(::coop::config_registry::rows::net_port));
}

// The Config a host starts with, chosen from the master's answer to its announce. Hosting never depends on a reachable master
// (MTA precedent: the server runs regardless of the master list), so all three ways start a session: DIRECT hosts a plain
// LanDirect UDP listen on `port` (announced with that port: the master records conn="direct" and the announce's source
// address, and /v1/join hands joiners "ip:port"); AUTO with the announce ok takes the master's P2P Config; AUTO with no answer
// falls back to a LanDirect listen on `port`.
net::Config HostSessionConfig(const net::lobby::HostInfo& info, bool direct, uint16_t port, net::online_services::Origin masterOrigin) {
    if (!direct && info.ok) return hs::LobbyP2PConfig(net::Role::Host, info, masterOrigin);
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

}  // namespace coop::host_start
