// coop/session/session_join.cpp -- the session manager's join lane: a lobby join through its master, a join by game code,
// a Join by IP to an address and a P2P connect to an identity, the join password the prompt lends
// them, and the version pre-flight a lobby join makes first. The host lane is session_manager.cpp.

#include "coop/session/session_manager.h"
#include "coop/game_build/game_build.h"


#include "coop/config/config.h"           // Resolve* -- the join password and host identity rows
#include "coop/config/config_registry.h"
#include "coop/net/endpoint_log.h"
#include "coop/net/lobby_code.h"    // the classifier, the answers' meaning and the seam of a join by code
#include "coop/net/master_slots.h"  // DefaultSignalingUrl -- a P2P connect's relay when none is named
#include "coop/net/peer_identity.h"  // LocalIdentityString -- a code that names this machine's own game
#include "coop/net/protocol.h"      // kProtocolVersion, kDefaultPort, kReleasesUrl
#include "coop/session/host_state.h"  // the action latch, QueueStart, SubstrateRefusal, host_notice::Say
#include "coop/session/code_join_end.h"  // the gate every ending of a join by code passes
#include "coop/session/join_progress.h"
#include "coop/session/shutdown.h"
#include "coop/version.h"  // kGameTarget -- the game half of the pre-flight's pair
#include "l10n/l10n.h"
#include "ue_wrap/core/log.h"

#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <exception>
#include <optional>
#include <mutex>
#include <string>
#include <thread>

namespace coop::session_manager {

using coop::host_state::g_actionBusy;
using coop::host_state::LobbyP2PConfig;
using coop::host_state::QueueStart;
using coop::host_state::SubstrateRefusal;

namespace {

namespace lobby = coop::net::lobby;
namespace lobby_code = coop::net::lobby_code;
namespace slots = coop::net::master_slots;

// The password for the join the player is about to make, set by the prompt just before Connect
// and consumed by whichever lane starts. Not a config row: writing someone else's lobby password
// into our ini would persist a secret the player was lent, and the ini is what people paste into
// bug reports.
// How the join attempt last begun was started (see JoinAttempt). Written where an attempt begins, with its loading state, and
// read from whatever thread raises a refusal, so it is guarded.
std::mutex  g_attemptMu;
JoinAttempt g_attempt;

// The join by code in flight is the gate's arming (code_join_end.h), from the accepted JoinByCode to its first ending.
void EndCodeJoin(CodeJoinEnding how, net::EndReason reason) { CodeJoinGate().End(CodeJoinEnd{how, reason}); }

// join_progress's end listener, set by the first join by code: every way a join ends reaches here, and only the code join's
// is told on.
void OnJoinEnded(coop::join_progress::Ending how, net::EndReason code) { CodeJoinGate().End(CodeJoinEndFor(how, code)); }

void NoteAttempt(JoinRoute route, const std::string& address) {
    // An attempt of another route begun over a code join that never ended supersedes it.
    if (route != JoinRoute::CodeScreen) EndCodeJoin(CodeJoinEnding::Cancelled, net::EndReason::None);
    std::lock_guard<std::mutex> lk(g_attemptMu);
    g_attempt = JoinAttempt{route, address};
}

// A refusal of the code door that has no end reason: its text, for the window to show in place of the busy sentence.
bool DeclineCode(net::Refusal* out, const std::string& why) {
    if (out) out->detail = why;
    return false;
}

std::mutex  g_joinPwMu;
std::string g_joinPassword;

// The one place a joiner's password is resolved, and it takes: the prompt's value wins and is
// cleared, so it can never ride into the next connection (connect to locked lobby A, then
// direct-connect to B, and B would receive a tag over A's secret). The fallback is
// net.join_password, never net.lobby_password: that is what the player's own hosted sessions
// require, and offering it to every locked host reached is a leak. The fallback serves the
// client with no prompt (scripted, LAN, dedicated).
std::string TakeJoinPassword() {
    {
        std::lock_guard<std::mutex> lk(g_joinPwMu);
        if (!g_joinPassword.empty()) {
            std::string taken;
            taken.swap(g_joinPassword);
            return taken;
        }
    }
    return ::coop::config::ResolveString(::coop::config_registry::rows::net_join_password);
}

// "host" or "host:port" to host + port (kDefaultPort without one). IPv4 or a hostname; bracketed
// IPv6 is not parsed.
bool ParseHostPort(const std::string& in, std::string& host, uint16_t& port) {
    std::string s = in;
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) s.erase(s.begin());
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r' ||
                          s.back() == '\n')) s.pop_back();
    if (s.empty()) return false;
    const size_t colon = s.rfind(':');
    if (colon == std::string::npos) { host = s; port = net::kDefaultPort; return true; }
    host = s.substr(0, colon);
    const unsigned long raw = std::strtoul(s.c_str() + colon + 1, nullptr, 10);
    if (host.empty() || raw == 0 || raw > 65535) return false;
    port = static_cast<uint16_t>(raw);
    return true;
}

// The version verdict: per-lobby equality on the pair, game target then build, each tier a hard
// refusal; the popup names the first mismatching axis and who updates. Empty or zero remote
// fields skip their tier (the Join wire gate and the header backstop cover them). Empty =
// compatible.
struct PreflightVerdict {
    net::EndReason code = net::EndReason::None;  // None = compatible
    std::string    text;                         // the two builds, for the notice's detail
};

PreflightVerdict VersionMismatchVerdict(const std::string& hostGame, int hostProto,
                                        const std::string& hostGameBuild) {
    // The tier is VersionMismatchTier's; this adds the refusal's code and the two builds' text.
    switch (VersionMismatchTier(hostGame, hostProto, hostGameBuild)) {
    case VersionTier::GameTarget:
        return {net::EndReason::GameVersionMismatch,
                std::string("host plays VOTV ") + hostGame + ", you have VOTV " +
                    coop::version::kGameTarget};
    case VersionTier::GameBuild:
        return {net::EndReason::GameVersionMismatch,
                "host plays VOTV " + coop::game_build::VersionText(hostGameBuild) + ", you have VOTV " +
                    coop::game_build::VersionText(coop::game_build::Running().id.key)};
    case VersionTier::HostOlder:
    case VersionTier::HostNewer: {
        const bool hostNewer = hostProto > static_cast<int>(net::kProtocolVersion);
        return {hostNewer ? net::EndReason::HostNewer : net::EndReason::HostOlder,
                std::string("host runs b") + std::to_string(hostProto) + ", you run b" +
                    std::to_string(net::kProtocolVersion) +
                    (hostNewer ? std::string(" -- update: ") + net::kReleasesUrl : "")};
    }
    case VersionTier::Compatible:
        break;
    }
    return {};
}

// The back half of a join the master answered, for a lobby id and for a code alike: the answer's dial, Direct or P2P, queued as
// the session start, with `password` for the host's admission. `who` names the join in the log, and is never a code. A direct
// address that does not parse fails the join here. `masterOrigin` is the answering master's slot, which a P2P dial's relay
// inherits for the online-services backstop.
void DialFromJoinInfo(const lobby::JoinInfo& info, const std::string& password, net::online_services::Origin masterOrigin,
                      const std::string& who) {
    // A host on this very key is this game's twin: a second game on one key file, or on a copy of it. The dial stops here and not at the
    // host's own refusal (session_receive.cpp), because a relay keeps one connection a key: ours would push the host's off
    // it, and nobody could join the host any more.
    const std::string& ours = net::peer_identity::LocalIdentityString();
    if (!ours.empty() && info.hostIdentity == ours) {
        UE_LOGW("session_manager: %s refused -- the host runs on this game's own key [%s]", who.c_str(),
                net::Describe(net::EndReason::HostsOwnIdentity).id);
        coop::join_progress::Fail(net::EndReason::HostsOwnIdentity, "");
        return;
    }
    net::Config cfg;
    cfg.role = net::Role::Client;
    if (info.direct) {
        // A direct lobby: the master handed us the host's forwarded ip:port, a plain
        // LanDirect dial, the browser's manual Join by IP shape.
        std::string host;
        uint16_t port = 0;
        if (!ParseHostPort(info.addr, host, port)) {
            UE_LOGW("session_manager: %s -- bad direct addr '%s'", who.c_str(),
                    ue_wrap::log::Addr(info.addr).c_str());
            coop::join_progress::Fail(net::EndReason::BadAddress, "");
            return;
        }
        cfg.topology = net::Topology::LanDirect;
        cfg.peerIp = host;
        cfg.port = port;
        cfg.lobbyPassword = password;
        // Which host is at that address, when the master says: the binding a locked
        // DIRECT lobby needs before the joiner may send a password proof. Empty against
        // an old master, deliberately: open direct lobbies join fine, locked ones
        // refuse with a sentence.
        cfg.hostIdentity = info.hostIdentity;
        QueueStart(cfg, 0);   // a client start: no world to check
        UE_LOGI("session_manager: JOIN ready -- DIRECT lobby (LanDirect dial; session boot = harness Tier 2)");
        return;
    }
    cfg = LobbyP2PConfig(net::Role::Client, info, masterOrigin);
    cfg.hostIdentity = info.hostIdentity;
    cfg.lobbyPassword = password;
    QueueStart(cfg, 0);   // a client start: no world to check
    UE_LOGI("session_manager: JOIN ready -- host=%s (session boot = harness Tier 2)", info.hostIdentity.c_str());
}

}  // namespace

void SetJoinPassword(const std::string& password) {
    std::lock_guard<std::mutex> lk(g_joinPwMu);
    // An empty value is a clear, not an ignore (the opposite of SetNickname): a player who backs
    // out of the password prompt must not carry the last lobby's secret into the next connection.
    g_joinPassword = password;
}

namespace {
// A join this build cannot start, refused before any cover or connect, as the version gate refuses one;
// `out` (reset by the caller) gets the refusal.
bool RefusedBySubstrate(const char* what, net::Refusal* out) {
    const net::Refusal r = SubstrateRefusal();
    if (r.code == net::EndReason::None) return false;
    if (out) *out = r;
    UE_LOGW("session_manager: %s refused -- [%s] %s (%s)", what, net::Describe(r.code).id,
            net::Describe(r.code).text, ue_wrap::log::Text(r.detail).c_str());
    coop::join_progress::RefuseJoin(r.code, r.detail);
    return true;
}
}  // namespace

VersionTier VersionMismatchTier(const std::string& hostGame, int hostProto, const std::string& hostGameBuild) {
    // Tier 1, the game cook: reachable with an equal build (a recook adaptation need not change the
    // wire), hence its own tier.
    if (!hostGame.empty() && hostGame != coop::version::kGameTarget) return VersionTier::GameTarget;
    // Tier 1b, the game each side runs: one Multivoid on two different games. The row's key, when the
    // master lists it; the Join's own gate compares it either way.
    if (coop::game_build::DiffersFromOurs(hostGameBuild)) return VersionTier::GameBuild;
    // Tier 2, the build (the wire revision).
    if (hostProto > 0 && hostProto != static_cast<int>(net::kProtocolVersion))
        return hostProto > static_cast<int>(net::kProtocolVersion) ? VersionTier::HostNewer : VersionTier::HostOlder;
    return VersionTier::Compatible;
}

bool JoinLobby(const std::string& masterUrl, const std::string& lobbyId,
               const std::string& displayName, int hostProto, const std::string& hostGame,
               const std::string& hostGameBuild, net::Refusal* refused) {
    if (refused) *refused = net::Refusal{};
    // Never connect to our own lobby (the host clicking its own listed server); rejected before any
    // loading state is raised.
    if (!lobbyId.empty() && lobbyId == OwnLobbyId()) {
        UE_LOGW("session_manager: refusing to join our OWN lobby '%s' -- you are the host", lobbyId.c_str());
        coop::host_notice::Say(l10n::T("That's your own server -- you're already hosting it."));
        return false;
    }
    // A row listed before the online-services switch went off: its master is ours and the switch says no new contact.
    if (slots::ServicesOffFor(masterUrl)) {
        UE_LOGI("online: join not started: online services off");
        const std::string text = net::Describe(net::EndReason::OnlineServicesOff).text;
        coop::join_progress::RefuseJoin(net::EndReason::OnlineServicesOff, text);
        if (refused) *refused = net::Refusal{net::EndReason::OnlineServicesOff, text};
        return false;
    }
    if (RefusedBySubstrate("JOIN", refused)) return false;
    // The version gate, pre-flight from the browser row ("show normally, reject on Join"); the Join
    // wire gate re-validates live and the header close is the final backstop. Rejected through the
    // connect-failed popup, not the footer.
    {
        const PreflightVerdict verdict = VersionMismatchVerdict(hostGame, hostProto, hostGameBuild);
        if (verdict.code != net::EndReason::None) {
            UE_LOGW("session_manager: JOIN rejected -- [%s] %s (host game='%s' b%d; ours %s b%u)",
                    net::Describe(verdict.code).id, ue_wrap::log::Text(verdict.text).c_str(), ue_wrap::log::Text(hostGame).c_str(),
                    hostProto, coop::version::kGameTarget,
                    static_cast<unsigned>(net::kProtocolVersion));
            coop::join_progress::RefuseJoin(verdict.code, verdict.text);
            if (refused) *refused = net::Refusal{verdict.code, verdict.text};
            return false;
        }
    }
    if (g_actionBusy.exchange(true)) { UE_LOGW("session_manager: action busy -- Join ignored"); return false; }
    // Raise the join state before the master round trip, so the cover shows at once; on a master
    // failure the worker Fails it (drops the cover, reopens the browser). A lobby with no name gives
    // the cover no label.
    UE_LOGI("session_manager: JoinLobby '%s' -- connecting to lobby '%s'", lobbyId.c_str(),
            ue_wrap::log::Text(displayName).c_str());
    NoteAttempt(JoinRoute::BrowserRow, std::string());
    coop::join_progress::BeginConnect(displayName, coop::join_progress::Stage::FindingHost);
    std::thread([masterUrl, lobbyId] {
        try {
            // Shutdown race: BeginConnect raised the cover before this worker spawned, so every
            // exit drops it.
            if (coop::shutdown::IsShuttingDown()) {
                coop::join_progress::Fail(net::EndReason::ShuttingDown, "");
                g_actionBusy.store(false);
                return;
            }
            const lobby::JoinInfo info = lobby::LobbyClient::Join(masterUrl, lobbyId, 8000);
            if (info.ok && !coop::shutdown::IsShuttingDown()) {
                DialFromJoinInfo(info, TakeJoinPassword(), slots::OriginOf(masterUrl), "JoinLobby '" + lobbyId + "'");
            } else if (!info.ok) {
                UE_LOGW("session_manager: JoinLobby '%s' failed", lobbyId.c_str());
                coop::join_progress::Fail(net::EndReason::MasterUnreachable, "");
            } else {
                // info.ok but shutdown raced true between the check and here: neither branch ran,
                // so drop the cover explicitly.
                coop::join_progress::Fail(net::EndReason::ShuttingDown, "");
            }
        } catch (const std::exception& e) {
            UE_LOGW("session_manager: JoinLobby worker exception: %s", ue_wrap::log::Text(e.what()).c_str());
            coop::join_progress::Fail(net::EndReason::JoinError, e.what());
        }
        g_actionBusy.store(false);
    }).detach();
    return true;
}

bool JoinByCode(const std::string& code, const std::string& password, net::Refusal* refused) {
    if (refused) *refused = net::Refusal{};
    // The Public list with Master server and relay off, first of all since no code helps then: refused as a join from a listed row
    // is (JoinLobby), so the notice and the caller's `refused` say MV-J34, no request is made, and the code-join gate is never
    // armed (its end observers are not told).
    const net::EndReason held = lobby_code::CodeJoinRefusalReason();
    if (held != net::EndReason::None) {
        const std::string text = net::Describe(held).text;
        UE_LOGI("online: join by code not started: [%s] online services off", net::Describe(held).id);
        coop::join_progress::RefuseJoin(held, text);
        if (refused) *refused = net::Refusal{held, text};
        return false;
    }
    if (RefusedBySubstrate("JOIN by code", refused)) return false;
    // The classifier is the one gate on what leaves this machine: a window has already said why it would not send, and a
    // caller that is no window gets the same answer.
    const std::optional<std::string> sendable = lobby_code::NormaliseForSend(code);
    if (!sendable) {
        UE_LOGW("session_manager: JoinByCode ignored -- that is not a game code");
        return DeclineCode(refused, lobby_code::kNotACode);
    }
    const slots::Slot master = slots::Selected();
    const std::string problem = lobby_code::MasterProblem(master.url, slots::SelectedIndex());
    if (!problem.empty()) {
        UE_LOGW("session_manager: JoinByCode refused -- %s", problem.c_str());
        return DeclineCode(refused, problem);
    }
    if (g_actionBusy.exchange(true)) { UE_LOGW("session_manager: action busy -- JoinByCode ignored"); return false; }
    // The end of this join reaches the observers through join_progress, from the first one on.
    static const bool listening = [] { coop::join_progress::SetEndListener(&OnJoinEnded); return true; }();
    (void)listening;
    // The password is lent as a lobby join's is: set now, taken by the dial.
    SetJoinPassword(password);
    UE_LOGI("session_manager: JoinByCode -- asking the %s list", slots::LogName(master.url).c_str());
    NoteAttempt(JoinRoute::CodeScreen, std::string());
    CodeJoinGate().Arm();
    coop::join_progress::BeginConnect("", coop::join_progress::Stage::FindingHost);   // a code names no host
    // The code is copied into the worker's request and appears in no string it formats.
    std::thread([masterUrl = master.url, request = *sendable] {
        try {
            if (coop::shutdown::IsShuttingDown()) {
                coop::join_progress::Fail(net::EndReason::ShuttingDown, "");
                g_actionBusy.store(false);
                return;
            }
            const lobby::JoinInfo info = lobby::LobbyClient::JoinByCode(masterUrl, request, 8000);
            if (!info.ok) {
                const net::EndReason why = lobby_code::ReasonOf(info.status, info.error);
                UE_LOGW("session_manager: JoinByCode failed -- [%s]", net::Describe(why).id);
                coop::join_progress::Fail(why, "");
            } else if (coop::shutdown::IsShuttingDown()) {
                coop::join_progress::Fail(net::EndReason::ShuttingDown, "");
            } else if (!coop::net::peer_identity::LocalIdentityString().empty() &&
                       info.hostIdentity == coop::net::peer_identity::LocalIdentityString()) {
                // A host typing its own code, refused as its own lobby id is (JoinLobby): a joiner never connects to itself.
                // The code window says so in its own words (the observers are told first); the cover is already up, so the
                // join is cancelled, which is silent.
                UE_LOGW("session_manager: refusing to join our OWN game by code -- you are the host");
                EndCodeJoin(CodeJoinEnding::OwnGame, net::EndReason::None);
                coop::join_progress::RequestCancel();
            } else {
                UE_LOGI("session_manager: joined by code: conn=%s", info.direct ? "direct" : "p2p");
                DialFromJoinInfo(info, TakeJoinPassword(), slots::OriginOf(masterUrl), "JoinByCode");
            }
        } catch (const std::exception& e) {
            UE_LOGW("session_manager: JoinByCode worker exception: %s", ue_wrap::log::Text(e.what()).c_str());
            coop::join_progress::Fail(net::EndReason::JoinError, e.what());
        }
        g_actionBusy.store(false);
    }).detach();
    return true;
}

bool ConnectDirect(const std::string& hostPort, net::Refusal* refused, JoinRoute route) {
    if (refused) *refused = net::Refusal{};
    if (RefusedBySubstrate("Join by IP", refused)) return false;
    if (g_actionBusy.exchange(true)) { UE_LOGW("session_manager: action busy -- Direct ignored"); return false; }
    std::string host;
    uint16_t port = 0;
    const bool ok = ParseHostPort(hostPort, host, port);
    if (ok) {
        net::Config cfg;
        cfg.role = net::Role::Client;
        cfg.topology = net::Topology::LanDirect;
        cfg.peerIp = host;
        cfg.port = port;
        cfg.lobbyPassword = TakeJoinPassword();
        // Which host we expect at that address, if the player was told: a direct connect names a
        // place, and the row gives a friend who was given the host's `gen:` line the binding an
        // AUTO joiner gets from the master. Empty stays empty and is true: an unbound joiner can
        // join any open server and is refused by a locked one with a sentence.
        cfg.hostIdentity =
            ::coop::config::ResolveString(::coop::config_registry::rows::net_host_identity);
        // This machine named this address (a typed box or its own configuration;
        // net::Config::selfAddressed). The only place in the tree that sets it.
        cfg.selfAddressed = true;
        // The browser-only loading state; a dead address fails asynchronously (GNS never reaches
        // Connected) and net_pump's connect-fail detector drops the cover.
        NoteAttempt(route, hostPort);
        coop::join_progress::BeginConnect(host, coop::join_progress::Stage::Dialing);
        QueueStart(cfg, 0);   // a client start: no world to check
        UE_LOGI("session_manager: DIRECT connect queued -> %s:%u (session boot = harness Tier 2)",
                ue_wrap::log::Addr(host).c_str(), static_cast<unsigned>(port));
    } else {
        UE_LOGW("session_manager: bad direct address '%s'",
                ue_wrap::log::Addr(hostPort).c_str());
    }
    g_actionBusy.store(false);
    return ok;
}

bool ConnectP2PDirect(const std::string& hostIdentity, const net::Config& p2pFields, net::Refusal* refused) {
    // The P2P twin of ConnectDirect: dial a host by identity through a signaling server with no
    // master in the loop, for the env test client and for a dev dialling a `gen:` line copied from
    // a log. The signaling and ICE half comes from the caller's already resolved config:
    // FillP2PFields is the one place those fields are assembled.
    if (refused) *refused = net::Refusal{};
    if (RefusedBySubstrate("P2P connect", refused)) return false;
    if (g_actionBusy.exchange(true)) {
        UE_LOGW("session_manager: action busy -- P2P connect ignored");
        return false;
    }
    bool ok = false;
    if (hostIdentity.empty()) {
        UE_LOGW("session_manager: P2P connect needs a host identity (`gen:<64 hex>`)");
    } else if (p2pFields.signalingUrl.empty() && slots::DefaultSignalingUrl().empty()) {
        // An empty relay is the chosen master's (the P2P entry resolves it); with no master
        // either, there is nowhere to rendezvous.
        UE_LOGW("session_manager: P2P connect needs a signaling server (net.signaling is empty "
                "and no master is chosen)");
    } else {
        net::Config cfg = p2pFields;
        cfg.role = net::Role::Client;
        cfg.topology = net::Topology::P2P;
        cfg.hostIdentity = hostIdentity;
        cfg.lobbyPassword = TakeJoinPassword();
        NoteAttempt(JoinRoute::Other, std::string());
        coop::join_progress::BeginConnect(hostIdentity, coop::join_progress::Stage::Dialing);
        QueueStart(cfg, 0);   // a client start: no world to check
        UE_LOGI("session_manager: P2P connect queued -> host '%s' via signaling %s "
                "(session boot = harness Tier 2)", hostIdentity.c_str(),
                cfg.signalingUrl.empty()
                    ? "(the chosen master's)"
                    : coop::net::endpoint_log::LogEndpoint(cfg.signalingUrl).c_str());
        ok = true;
    }
    g_actionBusy.store(false);
    return ok;
}

bool QueueDrillStart(const net::Config& cfg) {
    // The dev gate the lab's other overrides use: the master switch with devkeys, plus this drill's own row.
    const bool devSwitch = ::coop::config::MasterEnabled() &&
                           ::coop::config::ResolveFlag(::coop::config_registry::rows::devkeys);
    if (!devSwitch || !::coop::config::ResolveFlag(::coop::config_registry::rows::offline_drill)) {
        UE_LOGW("session_manager: QueueDrillStart refused -- the dev switch and the offline_drill row are not both on");
        return false;
    }
    if (g_actionBusy.exchange(true)) {
        UE_LOGW("session_manager: action busy -- drill start ignored");
        return false;
    }
    NoteAttempt(JoinRoute::Other, std::string());
    coop::join_progress::BeginConnect("offline drill", coop::join_progress::Stage::Dialing);
    QueueStart(cfg, 0);   // a client start: no world to check
    UE_LOGI("session_manager: drill start queued (the way a menu join queues)");
    g_actionBusy.store(false);
    return true;
}

void AddCodeJoinEndObserver(CodeJoinEndObserver observer) { CodeJoinGate().AddObserver(observer); }

bool CodeJoinInFlight() { return CodeJoinGate().Armed(); }

JoinAttempt CurrentJoinAttempt() {
    std::lock_guard<std::mutex> lk(g_attemptMu);
    return g_attempt;
}

}  // namespace coop::session_manager
