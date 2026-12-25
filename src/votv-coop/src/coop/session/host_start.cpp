// coop/session/host_start.cpp -- see coop/session/host_start.h.

#include "coop/session/host_start.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/hs_drill.h"           // the busy-port and relay arms' seams
#include "coop/dev/world_kind_probe.h"   // its census of the world's actors at the host start
#include "coop/net/end_reason.h"
#include "coop/net/ice_policy.h"
#include "coop/net/master_slots.h"
#include "coop/net/udp_port_holder.h"
#include "coop/save/save_transfer.h"
#include "coop/save/slot_lock.h"         // NameHostedSlot
#include "coop/session/host_code.h"
#include "coop/session/session_manager.h"   // Nickname
#include "coop/session/shutdown.h"
#include "coop/text/utf8_codec.h"
#include "l10n/l10n.h"
#include "ue_wrap/core/game_thread.h"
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

// DerivedName's decision, from its two inputs.
std::string DerivedNameFor(const std::string& nick, bool showName) {
    if (nick.empty() || !showName) return l10n::T("Multivoid game");
    char text[256];
    l10n::Fmt(text, sizeof(text), l10n::T("%s's game"), nick.c_str());
    return text;
}

std::string CouldNotStartBecause(const char* what) {
    char text[512];
    l10n::Fmt(text, sizeof(text), l10n::T("Could not start multiplayer: %s"), what);
    return host_notice::WithHostAgain(text);   // said once the world has loaded
}

// A UDP port another process holds. The listen would not say so (coop/net/udp_port_holder.h), so it is asked here, before
// anything listens. The holder's file name is a personal value: it is in the refusal's detail, which host_notice writes out for
// the player, and in no log line of this module.
net::Refusal PortRefusal(uint16_t port) {
    if (coop::dev::hs_drill::PortCheckOff()) return {};   // the drill's red arm
    const auto held = net::udp_port_holder::Query(port, coop::dev::hs_drill::PortHeldByDrill());
    if (!held) return {};
    UE_LOGW("host_start: UDP port %u is held by process %u (%s)", static_cast<unsigned>(port), held->pid,
            held->sameProgram ? "another copy of the game" : held->program.empty() ? "its program cannot be read" : "another program");
    return {net::EndReason::UdpPortInUse, net::UdpPortDetail(port, held->sameProgram, held->program)};
}

// What Session::Start would refuse is refused before the start is queued, on the Config the start will take; and a direct listen
// on a port another process holds, which Session::Start would not refuse.
net::Refusal StartRefusal(const net::Config& cfg) {
    if (const net::Refusal r = net::OnlineServicesRefusal(cfg); r.code != net::EndReason::None) return r;
    if (const net::Refusal r = net::IcePolicyRefusal(net::ResolveIcePolicy(), cfg); r.code != net::EndReason::None) return r;
    if (cfg.role == net::Role::Host && cfg.topology == net::Topology::LanDirect) return PortRefusal(cfg.port);
    return {};
}

// The port refusal's detail names another program (PortRefusal has logged the holder without the name), so it is not printed
// here.
void LogRefusal(const net::Refusal& r) {
    UE_LOGW("host_start: refused -- [%s] %s", net::Describe(r.code).id,
            r.code == net::EndReason::UdpPortInUse ? "another process holds the UDP port" : ue_wrap::log::Text(r.detail).c_str());
}

}  // namespace

std::string DerivedName() {
    return DerivedNameFor(coop::session_manager::Nickname(),
                          coop::config::ResolveFlag(::coop::config_registry::rows::net_show_my_name));
}

bool RunDerivedNameSelftest() {
    // The named form is the player's language's: it holds the nickname and is not the generic name.
    const std::string generic = l10n::T("Multivoid game");
    const std::string named = DerivedNameFor("Ann", true);
    const bool pass = named.find("Ann") != std::string::npos && named != generic && DerivedNameFor("Ann", false) == generic &&
                      DerivedNameFor("", true) == generic;
    if (pass) UE_LOGI("host_start name selftest: 3/3 PASS");
    else UE_LOGE("host_start name selftest FAIL: a derived game name is wrong");
    return pass;
}

void SayOpenPort(uint16_t port) {
    char text[256];
    l10n::Fmt(text, sizeof(text), l10n::T("Open UDP port %u in your router for friends outside your network."),
              static_cast<unsigned>(port));
    host_notice::Say(text);
}

net::Refusal PreArmRefusal(bool direct, bool listed) {
    UE_ASSERT_GAME_THREAD("host_start::PreArmRefusal");
    if (const net::Refusal r = hs::SubstrateRefusal(); r.code != net::EndReason::None) return r;
    // An Automatic host, or a listed Open port host, asks our master: refused here while online services are off and the chosen
    // master is the Public one. An unlisted Open port host starts anyway: its hidden announce is made beside the start and, with
    // services off, is kept for Online services coming on.
    if ((!direct || listed) && slots::ServicesOffFor(slots::Selected().url)) return {net::EndReason::OnlineServicesOff, {}};
    net::Config cfg;
    cfg.role = net::Role::Host;
    cfg.topology = direct ? net::Topology::LanDirect : net::Topology::P2P;
    const net::IcePolicy policy = net::ResolveIcePolicy();
    if (!policy.readable) {
        if (const net::Refusal r = net::IcePolicyRefusal(policy, cfg); r.code != net::EndReason::None) return r;
    }
    return direct ? PortRefusal(PlayerListenPort()) : net::Refusal{};
}

namespace {

// An Open port host that is not listed: the start does not wait on the master. The announce is armed and made on a worker through
// host_state::AnnounceFromArm. The lobby's end does not wait for it: the end cancels it, and an announce that finishes after the
// session is over applies nothing and leaves no lobby behind. Its failure leaves the arm for a Retry, for Online services coming on
// and for a Show tick, and the announcer retries by itself while the master may still answer.
void AnnounceHiddenInBackground() {
    std::thread([] {
        try {
            if (coop::shutdown::IsShuttingDown()) return;
            // The drill's control-announce defect: the announce is never made, so the step ends with no code.
            if (coop::config::ResolveFlag(coop::config_registry::rows::k2_red_no_announce)) {
                host_code::AnnounceStepFinished(/*skipped=*/true);
                return;
            }
            hs::AnnounceFromArm(false);
            host_code::AnnounceStepFinished(/*skipped=*/false);
        } catch (const std::exception& e) {
            UE_LOGW("host_start: the hidden announce stopped on an exception: %s", ue_wrap::log::Text(e.what()).c_str());
            host_code::AnnounceStepFinished(/*skipped=*/false);
        } catch (...) {
            UE_LOGW("host_start: the hidden announce stopped on an exception: an unknown error");
            host_code::AnnounceStepFinished(/*skipped=*/false);
        }
    }).detach();
}

// The start once the one-action latch is the caller's: released on every path, here or by the worker that takes it over.
bool StartLatched(const std::wstring& slot, const std::string& name, bool listed, const std::string& password,
                  bool direct) {
    using hs::g_actionBusy;
    coop::dev::world_kind_probe::CensusIfOn("at the host session start");
    coop::save_transfer::SetHostSlot(slot);
    coop::slot_lock::NameHostedSlot(slot);    // the save this start holds (harness/host_slot_gate)
    const uint32_t generation = WI::Generation();
    const std::string world = coop::text::ToUtf8(slot);
    const std::string masterUrl = slots::Selected().url;
    const uint16_t port = PlayerListenPort();
    const bool locked = !password.empty();

    // An Open port host on a held port announces nothing and begins no session.
    if (direct) {
        if (const net::Refusal r = PortRefusal(port); r.code != net::EndReason::None) {
            LogRefusal(r);
            host_notice::SayCouldNotStart(r);
            g_actionBusy.store(false);
            return false;
        }
    }

    // A DIRECT session that is not listed: its Config is built from the listen port alone and queued at once. The master still
    // holds a hidden record of it, which is how the host has a join code, and the Show tick lists that record. Hide = told to the
    // master but not shown: MTA's `ase 0` and Source's hide_server both leave the master untold
    // (reference/mtasa-blue/Server/mods/deathmatch/logic/CMainConfig.h:71-73, reference/source-sdk-2013/src/public/steam/isteamgameserver.h:147),
    // TF2's `hidden` tag registers and hides (reference/source-sdk-2013/src/game/server/tf/tf_gc_server.cpp:2647); a join code is a
    // lookup in the master, so it must hold the row (host_state.h SetListed).
    if (direct && !listed) {
        net::Config cfg;
        cfg.role = net::Role::Host;
        cfg.topology = net::Topology::LanDirect;
        cfg.port = port;
        cfg.lobbyPassword = password;
        if (const net::Refusal r = StartRefusal(cfg); r.code != net::EndReason::None) {
            LogRefusal(r);
            host_notice::SayCouldNotStart(r);
            g_actionBusy.store(false);
            return false;
        }
        hs::g_listedState.store(false, std::memory_order_relaxed);
        host_code::BeginSession(masterUrl, port);
        hs::ArmDeferredAnnounce(name, world, locked, static_cast<int>(port), /*listed=*/false, /*direct=*/true);
        hs::QueueStart(cfg, generation);
        UE_LOGI("host_start: hosting DIRECT/HIDDEN '%s' port=%u -- the hidden announce runs beside the start",
                ue_wrap::log::Text(name).c_str(), static_cast<unsigned>(port));
        AnnounceHiddenInBackground();
        g_actionBusy.store(false);
        return true;
    }

    // The announcer's generation as of this session's beginning: a session end before the worker's Host() moves it, and Host() then
    // asks the master nothing (the same stamp AnnounceArmed carries for the kept announce).
    const uint64_t announcerGen = hs::Announcer().Generation();
    host_code::BeginSession(masterUrl, direct ? port : uint16_t{0});
    host_notice::Say(l10n::T("Starting multiplayer..."));
    std::thread([masterUrl, name, world, locked, listed, direct, password, port, generation, announcerGen] {
        // An exception escaping a detached thread is std::terminate; the store(false) is outside the try so the latch clears on
        // every path.
        bool announced = false;
        const auto failed = [&announced, generation](const char* what) {
            UE_LOGW("host_start: worker exception -- host NOT started: %s", ue_wrap::log::Text(what).c_str());
            if (hs::HostWorldGone(generation)) host_notice::SayCancelled();
            else host_notice::Say(CouldNotStartBecause(what), hs::HostStatusKind::Failed);
            if (announced) hs::EndHostedLobby();
        };
        try {
            if (coop::shutdown::IsShuttingDown()) { g_actionBusy.store(false); return; }
            host_code::AnnounceBegin(masterUrl);
            const lobby::HostInfo info = hs::Announcer().Host(masterUrl, name, world, locked, listed, 8000,
                                                              direct ? static_cast<int>(port) : 0, announcerGen);
            announced = info.ok;
            if (coop::shutdown::IsShuttingDown()) {
                // The lobby the announce just made is withdrawn with the process, not left to the master's timeout.
                if (announced) hs::EndHostedLobby();
                g_actionBusy.store(false);
                return;
            }

            net::Config cfg = HostSessionConfig(info, direct, port, slots::OriginOf(masterUrl));
            cfg.lobbyPassword = password;
            // Refused before anything is said of the listing or the address: an Automatic host falling back to a held port
            // says that, not "hosting by address"; and one whose player chose the relay does not fall back at all, since an open
            // port, and the announce kept for it, would give out the address.
            net::Refusal r;
            if (!direct && !info.ok && !coop::dev::hs_drill::RelayCheckOff())
                r = net::OpenFallbackRefusal(net::ResolveIcePolicy(), info.servicesOff,
                                             info.refusedStatus != 0 ? host_notice::RefusalWord(info) : std::string());
            if (r.code == net::EndReason::None) r = StartRefusal(cfg);
            if (r.code != net::EndReason::None) {
                LogRefusal(r);
                // A player who left the world while the list was asked is not told how to leave it.
                if (hs::HostWorldGone(generation)) host_notice::SayCancelled();
                else host_notice::SayCouldNotStart(r);
                host_code::AnnounceStepFinished(/*skipped=*/false);
                // The lobby it announced goes with the refused start, and the listing mirrors return to the no-lobby values
                // even when nothing was announced (EndHostedLobby is a no-op for the announcer then).
                hs::EndHostedLobby();
                g_actionBusy.store(false);
                return;
            }
            if (info.ok && !listed) {
                // The lobby is CREATED hidden: the master holds it, the browser never lists it, and friends join it by its code.
                hs::g_listedState.store(false, std::memory_order_relaxed);
                UE_LOGI("host_start: announced HIDDEN -- lobby=%s world='%s'", lobby::LogId(info.lobbyId, false).c_str(),
                        ue_wrap::log::Text(world).c_str());
            } else if (!info.ok) {
                // The announce answered nothing: the fallback is a LanDirect listen, joinable by address, and the announce is kept
                // for a Retry. A host that fell back from Automatic is armed as the Direct listener it now is. Armed only while the
                // session it was made for is still the current one: an end that came meanwhile (Host() then asked nothing, or its
                // create was cancelled) has run its disarm, and an arm after it would outlive the session.
                if (!hs::ArmDeferredAnnounceIfCurrent(name, world, locked, static_cast<int>(port), listed, /*direct=*/true, announcerGen,
                                                      info.gen)) {
                    UE_LOGI("host_start: the session ended while the announce was made -- nothing is kept");
                } else {
                    hs::g_listedState.store(false, std::memory_order_relaxed);
                    UE_LOGW("host_start: the announce to '%s' was not made (%s) -- hosting by address on port %u",
                            slots::LogName(masterUrl).c_str(),
                            info.servicesOff ? "services off" : info.refusedStatus != 0 ? "refused" : "unreachable",
                            static_cast<unsigned>(port));
                    host_code::BecameDirect(port);
                    host_code::AnnounceFailed(info);
                    // What may clear is retried by the announcer itself, with the Direct request just armed.
                    hs::KeepTryingArmed(info, masterUrl);
                    if (info.servicesOff)
                        host_notice::Say(l10n::T(net::Describe(net::EndReason::OnlineServicesOff).text), hs::HostStatusKind::Unlisted);
                    else if (info.refusedStatus != 0)
                        host_notice::SayRefused(info);
                    else
                        host_notice::Say(l10n::T("Server list unreachable: hosting by address."), hs::HostStatusKind::Unlisted);
                }
            } else {
                hs::g_listedState.store(true, std::memory_order_relaxed);
                UE_LOGI("host_start: listed -- lobby=%s world='%s' (%s)", lobby::LogId(info.lobbyId, true).c_str(), ue_wrap::log::Text(world).c_str(),
                        direct ? "DIRECT" : "P2P");
                // An Open port game is told its port once the listen has succeeded (harness/session_runtime).
                if (!direct) host_notice::Say(l10n::T("Listed: friends find you in Join a game."));
            }
            host_code::AnnounceStepFinished(/*skipped=*/false);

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


bool StartHostingWorld(const std::wstring& slot, const std::string& name, bool listed, const std::string& password,
                       bool direct) {
    UE_ASSERT_GAME_THREAD("host_start::StartHostingWorld");
    if (const net::Refusal r = hs::SubstrateRefusal(); r.code != net::EndReason::None) {
        UE_LOGW("host_start: refused -- [%s] %s (%s)", net::Describe(r.code).id, net::Describe(r.code).text,
                ue_wrap::log::Text(r.detail).c_str());
        host_notice::SayCouldNotStart(r);
        return false;
    }
    if (hs::g_actionBusy.exchange(true)) {
        UE_LOGW("host_start: action busy -- the host start is ignored");
        host_notice::Say(host_notice::WithHostAgain(l10n::T("Could not start multiplayer: another host action is still running.")),
                         hs::HostStatusKind::Failed);
        return false;
    }
    // A throw before the worker owns the latch (the worker's thread could not be made, an allocation failed) would leave every
    // host and join "busy" for the process's life: the latch is released here, and the player told.
    const auto failed = [](const char* what) {
        hs::g_actionBusy.store(false);
        UE_LOGW("host_start: the start threw -- host NOT started: %s", ue_wrap::log::Text(what).c_str());
        host_notice::Say(CouldNotStartBecause(what), hs::HostStatusKind::Failed);
        return false;
    };
    try {
        return StartLatched(slot, name, listed, password, direct);
    } catch (const std::exception& e) {
        return failed(e.what());
    } catch (...) {
        return failed("an unknown error");
    }
}

void HostFromEnv(const std::string& name, const std::string& world, const net::Config& env) {
    // On the game thread: the start names the host slot and reads the world's generation there. The env host's lobby is
    // created HIDDEN unless the dev row env_host_listed says otherwise (a script or test lobby never shows in the browser,
    // not even for a beat; joiners connect by address or, with the row, through the browser).
    const bool listed = coop::config::ResolveFlag(coop::config_registry::rows::env_host_listed);
    ue_wrap::game_thread::Post([name, world, env, listed] {
        StartHostingWorld(coop::text::FromUtf8Lossy(world.data(), world.size()), name, listed, env.lobbyPassword,
                          /*direct=*/env.topology == net::Topology::LanDirect);
    });
}

uint16_t PlayerListenPort() {
    return static_cast<uint16_t>(::coop::config::ResolveInt(::coop::config_registry::rows::net_port));
}

// The Config a host starts with, chosen from the master's answer to its announce. Hosting never depends on a reachable master
// (MTA precedent: the server runs regardless of the master list), so all three ways start a session: DIRECT hosts a plain
// LanDirect UDP listen on `port` (announced with that port: the master records conn="direct" and the announce's source
// address, and /v1/join hands joiners "ip:port"); AUTO with the announce ok takes the master's P2P Config; AUTO with no answer
// falls back to a LanDirect listen on `port`, which StartLatched refuses when the player chose the relay (net.ice).
net::Config HostSessionConfig(const net::lobby::HostInfo& info, bool direct, uint16_t port, net::online_services::Origin masterOrigin) {
    if (!direct && info.ok) return hs::LobbyP2PConfig(net::Role::Host, info, masterOrigin);
    // AUTO with no answer from the master falls back to a LanDirect listen: a joiner needs the host's `gen:` identity to dial a
    // P2P host, that identity is published by /v1/join alone, and nothing else writes net.host_identity, so an unlisted P2P host
    // is unreachable even with a healthy signaling server. LanDirect stays reachable with no master alive, through the Join by IP
    // box that ships.
    net::Config cfg;
    cfg.role = net::Role::Host;
    cfg.topology = net::Topology::LanDirect;
    cfg.port = port;
    return cfg;
}

}  // namespace coop::host_start
