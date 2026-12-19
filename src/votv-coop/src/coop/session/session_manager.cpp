// coop/session/session_manager.cpp -- the session actions behind the menus: host (listed, direct,
// hidden), the listing transitions, the update check and the pending-start hand-off to the harness;
// the join lane is session_join.cpp. Master-server HTTP runs on detached workers.

#include "coop/session/session_manager.h"
#include "coop/game_build/game_build.h"

#include "session_manager_internal.h"  // co-located: what the host and join lanes share

#include "coop/build_trust/build_trust.h"  // StatusSuffix -- "(unofficial build)" on the label
#include "coop/config/config.h"           // Resolve* -- the password and net.port rows
#include "coop/config/config_registry.h"  // T7: the my-name default constant
#include "coop/net/announce_facts.h"  // EndHosting: the lobby's facts end with the lobby
#include "coop/net/lobby_announcer.h"
#include "coop/net/master_slots.h"  // which master a new lobby, the list and the update check use
#include "coop/net/protocol.h"  // kProtocolVersion (the b<N> build rev), kDefaultPort
#include "coop/session/join_progress.h"
#include "coop/session/shutdown.h"
#include "coop/version.h"  // kGameTarget -- the game half of the Paper-pair identity (CMake-generated)
#include "l10n/l10n.h"
#include "ue_wrap/core/log.h"

#include <algorithm>
#include <windows.h>

#include <exception>

#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <mutex>
#include <string>
#include <thread>

namespace coop::session_manager {

using namespace internal;

namespace {

namespace net = coop::net;
namespace lobby = coop::net::lobby;
namespace slots = coop::net::master_slots;


// Leaked process-lifetime singletons: no thread join runs at static destruction or DLL unload
// (coop/session/shutdown.h forbids join-from-teardown, a loader-lock deadlock), and the detached
// HTTP workers' captures stay valid for the process life.
lobby::LobbyClient& Client() { static auto* c = new lobby::LobbyClient(); return *c; }
lobby::LobbyAnnouncer& Announcer() { static auto* a = new lobby::LobbyAnnouncer(); return *a; }

// ---- the announce a hidden lobby does not make ----
// A hidden DIRECT lobby is never announced: the announce would hand the master the name, world,
// lock flag, cap, listen port, identity and source address, and a DIRECT Config is built from
// the listen port alone, so the round trip bought nothing but an instant un-hide. The announce
// is deferred here instead, and the scoreboard's "Show in server browser" performs it when the
// player asks. P2P is not covered: there the master is the rendezvous, so hiding stays a flag.
struct DeferredAnnounce {
    bool armed = false;       // a DIRECT lobby is live that the master has not been told of
    std::string masterUrl;
    std::string name;
    std::string world;
    bool locked = false;
    int directPort = 0;
};
std::mutex g_deferredMu;
DeferredAnnounce g_deferred;

// True while the live lobby is DIRECT: SetListed can then retract the lobby (/v1/leave) on an
// un-tick instead of settling for the visibility flag.
std::atomic<bool> g_hostIsDirect{false};

void ArmDeferredAnnounce(const std::string& masterUrl, const std::string& name,
                         const std::string& world, bool locked, int directPort) {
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

// g_hostStatus is the last host-action result the UI shows; g_hostKind says what kind of result it is (a drill and the
// browser's colour read it, never the text, which is in the player's language). All under g_cfgMu.
std::mutex g_cfgMu;
std::string g_hostStatus;
HostStatusKind g_hostKind = HostStatusKind::Info;
// The nickname default comes from the shared registry constant.
std::string g_nickname = coop::config_registry::kMyNameDefault;  // local display nickname (seeded from config; browser overwrites)

// One queued session start (last action wins until the harness consumes it).
std::mutex g_pendMu;
bool g_hasPending = false;
net::Config g_pending;
uint32_t g_pendingGeneration = 0;   // the world a host start was made for; 0 = a client start, no check

// One queued host-with-save: a {Config, SaveChoice} the harness drains, loads the world for, then
// starts. Separate from g_pending, which starts on the already loaded world.
std::mutex g_pendHostMu;
bool g_hasPendingHost = false;
PendingHost g_pendingHost;




// The port a DIRECT host listens on is the player's net.port, read when the host starts, like the
// password rows above, from the same row the host picker displays; MTA's server reads its listen
// port from its own config each time it starts the same way (CMainConfig::Load, serverport).
uint16_t PlayerListenPort() {
    return static_cast<uint16_t>(
        ::coop::config::ResolveInt(::coop::config_registry::rows::net_port));
}



// What an unlisted DIRECT host can honestly promise: an address is enough, and a password if
// there is one, which is exactly what the joiner's window asks for. The address includes the port
// whenever it is not the default, since a bare IP in the Join by address box dials kDefaultPort.
// `why` is a parameter because the three callers are unlisted for two different reasons (the
// master could not be reached, or the host chose it), and a builder that hardcoded one told the
// other something false about its own network. Each wording is one whole sentence per case (the lock
// changes the words after the address), so a translator orders it; the name and the ":port" are data.
enum class UnlistedWhy { HiddenByChoice, MasterUnreachableDirect, MasterUnreachableListen };

std::string UnlistedDirectStatus(UnlistedWhy why, const std::string& name, bool locked, uint16_t port) {
    const std::string at = port != net::kDefaultPort ? ":" + std::to_string(port) : std::string();
    char buf[512];
    switch (why) {
        case UnlistedWhy::HiddenByChoice:
            if (locked)
                l10n::Fmt(buf, sizeof(buf),
                          l10n::T("Hosting '%1$s' (open port) -- hidden by your choice, not listed; friends use "
                                  "Join by address with your address%2$s and the password"), name.c_str(), at.c_str());
            else
                l10n::Fmt(buf, sizeof(buf),
                          l10n::T("Hosting '%1$s' (open port) -- hidden by your choice, not listed; friends use "
                                  "Join by address with your address%2$s"), name.c_str(), at.c_str());
            break;
        case UnlistedWhy::MasterUnreachableDirect:
            if (locked)
                l10n::Fmt(buf, sizeof(buf),
                          l10n::T("Hosting (open port) -- the server list is unreachable, not listed; friends use "
                                  "Join by address with your address%s and the password"), at.c_str());
            else
                l10n::Fmt(buf, sizeof(buf),
                          l10n::T("Hosting (open port) -- the server list is unreachable, not listed; friends use "
                                  "Join by address with your address%s"), at.c_str());
            break;
        case UnlistedWhy::MasterUnreachableListen:
            if (locked)
                l10n::Fmt(buf, sizeof(buf),
                          l10n::T("Hosting (open port, the server list was unreachable) -- not listed; friends use "
                                  "Join by address with your address%s and the password"), at.c_str());
            else
                l10n::Fmt(buf, sizeof(buf),
                          l10n::T("Hosting (open port, the server list was unreachable) -- not listed; friends use "
                                  "Join by address with your address%s"), at.c_str());
            break;
    }
    return buf;
}

}  // namespace

namespace internal {

// Serialises the session-start actions (host, join, direct connect): one in flight at a time.
// Refresh is not gated.
std::atomic<bool> g_actionBusy{false};

void QueueStart(const net::Config& cfg, uint32_t worldGeneration) {
    std::lock_guard<std::mutex> lk(g_pendMu);
    g_pending = cfg;
    g_pendingGeneration = worldGeneration;
    g_hasPending = true;
}

}  // namespace internal

void SetHostStatus(const std::string& status, HostStatusKind kind) {
    std::lock_guard<std::mutex> lk(g_cfgMu);
    g_hostStatus = status;
    g_hostKind = kind;
}

HostStatusKind HostStatusKindNow() {
    std::lock_guard<std::mutex> lk(g_cfgMu);
    return g_hostKind;
}

std::string HostStatus() {
    std::lock_guard<std::mutex> lk(g_cfgMu);
    return g_hostStatus;
}

std::string OwnLobbyId() { return Announcer().OwnLobbyId(); }

namespace {
// A display name has no edge spaces -- the sanitiser's rule, applied where the name enters. Not a
// copy of config's TrimEdges, which strips CR and LF too and serves another layer.
std::string TrimNickEdges(const std::string& s) {
    const size_t b = s.find_first_not_of(" \t");
    if (b == std::string::npos) return std::string();
    const size_t e = s.find_last_not_of(" \t");
    return s.substr(b, e - b + 1);
}
}  // namespace

bool SetNickname(const std::string& nick) {
    const std::string t = TrimNickEdges(nick);
    if (t.empty()) return false;  // empty or all spaces: keep the last good name
    {
        std::lock_guard<std::mutex> lk(g_cfgMu);
        g_nickname = t;
    }
    UE_LOGI("session_manager: nickname '%s'", t.c_str());
    return true;
}


std::string Nickname() {
    std::lock_guard<std::mutex> lk(g_cfgMu);
    return g_nickname;
}

const char* GameTarget() { return coop::version::kGameTarget; }

std::string DisplayVersion() {
    // The version identity is the pair (game target, build number), with no separate mod semver;
    // the build number is kProtocolVersion, which moves exactly when compatibility moves.
    // Function-static: the inputs never change once the session runs, and the browser header calls
    // this every frame.
    // The running game build is decided at boot, before the menu's first call: a game this Multivoid was not
    // made for carries the mark wherever the label is shown.
    static const std::string kLabel = [] {
        // A tag follows the build number after one space, joined here so that no msgid carries the space.
        const auto spaced = [](const char* tag) { return *tag ? std::string(" ") + tag : std::string(); };
        const std::string unofficial = spaced(coop::build_trust::StatusSuffix());
        const std::string untested = spaced(coop::game_build::Running().kind == coop::game_build::Kind::Target
                                                ? "" : l10n::T("(untested game version)"));
        char label[160];
        l10n::Fmt(label, sizeof(label), l10n::T("Multivoid %1$s b%2$d%3$s%4$s"), coop::version::kGameTarget,
                  static_cast<int>(net::kProtocolVersion), unofficial.c_str(), untested.c_str());
        return std::string(label);
    }();
    return kLabel;
}

namespace {
// Version-line state; the main-menu label polls the line. Re-polled on each main-menu entrance,
// made safe by two guards: at most one fetch worker alive, and a minimum interval between fetch
// starts (a burst of entrances coalesces to one fetch).
std::mutex g_latestMu;
std::string g_latestLine;          // empty until a check completes WITH a verdict
bool g_latestOutdated = false;     // amber tint when true
LatestNote g_latestNote;           // what the last check found to say, for a translated surface
std::atomic<bool> g_latestInFlight{false};
std::atomic<uint64_t> g_latestFetchMs{0};  // GetTickCount64() of the last fetch START (0 = none yet)
constexpr uint64_t kLatestMinIntervalMs = 8000;  // no-DoS floor between /v1/latest fetches
}  // namespace

namespace {

// The version line and its note from the master's record, by the game this process runs
// (docs/versioning.md, "Which game is running"): on the target, the target's entry as before; on a known other build,
// the release made for that game; on an untested build, the newest release, named with its game. A master
// older than `games` gets today's comparison of its one record. No URL: the label is a one-line UTextBlock,
// not a hyperlink, so an address would cost ~37 characters to deliver a string nobody can act on.
void ComposeLatest(const lobby::LatestInfo& info, std::string* line, LatestNote* note, bool* outdated) {
    const int ours = static_cast<int>(net::kProtocolVersion);
    char buf[320];   // one line of the version label
    const auto tag = [](const lobby::LatestGame& g) { return g.mod.empty() ? "b" + std::to_string(g.proto) : g.mod; };
    const coop::game_build::Detected& running = coop::game_build::Running();
    lobby::LatestGame mine;
    if (!info.hasGames) {
        static std::atomic<bool> s_said{false};
        if (!s_said.exchange(true))
            UE_LOGW("session_manager: this master lists no release per game version -- the update check compares "
                    "its one record, which may be for another game");
        if (info.proto <= 0) return;
        mine = {coop::version::kGameTarget, info.proto, info.mod};
    } else if (running.kind == coop::game_build::Kind::Target) {
        const auto it = std::find_if(info.games.begin(), info.games.end(),
                                     [](const lobby::LatestGame& g) { return g.game == coop::version::kGameTarget; });
        if (it == info.games.end()) return;
        mine = *it;
    } else if (running.row) {
        const auto it = std::find_if(info.games.begin(), info.games.end(),
                                     [&](const lobby::LatestGame& g) { return g.game == running.row->version; });
        if (it == info.games.end()) return;
        *outdated = true;
        *note = {LatestNote::Kind::ForYourGame, tag(*it), it->game};
        l10n::Fmt(buf, sizeof(buf), l10n::T("%1$s -- for your game: %2$s"), DisplayVersion().c_str(),
                  note->mod.c_str());
        *line = buf;
        return;
    } else {
        const auto it = std::max_element(info.games.begin(), info.games.end(),
                                         [](const lobby::LatestGame& a, const lobby::LatestGame& b) {
                                             return a.proto < b.proto;
                                         });
        if (it == info.games.end()) return;
        *outdated = true;
        *note = {LatestNote::Kind::Newest, tag(*it), it->game};
        l10n::Fmt(buf, sizeof(buf), l10n::T("%1$s -- newest: %2$s for VOTV %3$s"), DisplayVersion().c_str(),
                  note->mod.c_str(), it->game.c_str());
        *line = buf;
        return;
    }
    if (mine.proto == ours) {
        l10n::Fmt(buf, sizeof(buf), l10n::T("%s (latest)"), DisplayVersion().c_str());
        *line = buf;
    } else if (mine.proto > ours) {
        *outdated = true;
        *note = {LatestNote::Kind::Update, tag(mine), mine.game};
        l10n::Fmt(buf, sizeof(buf), l10n::T("%1$s -- UPDATE AVAILABLE: %2$s"), DisplayVersion().c_str(),
                  note->mod.c_str());
        *line = buf;
    } else {
        // We are newer than the master's latest (a dev build); informational.
        l10n::Fmt(buf, sizeof(buf), l10n::T("%1$s (dev; latest released b%2$d)"), DisplayVersion().c_str(),
                  mine.proto);
        *line = buf;
    }
}

}  // namespace

void RefreshLatestVersion() {
    // Debounce: skip if a fetch started within the floor, or one is already running.
    const uint64_t now = ::GetTickCount64();
    const uint64_t last = g_latestFetchMs.load(std::memory_order_relaxed);
    if (last != 0 && now - last < kLatestMinIntervalMs) return;
    const std::string masterUrl = slots::Selected().url;
    if (masterUrl.empty()) return;  // the Custom slot with no address: no master to ask
    if (g_latestInFlight.exchange(true)) return;  // one worker at a time
    g_latestFetchMs.store(now, std::memory_order_relaxed);
    std::thread([masterUrl] {
        try {
            if (coop::shutdown::IsShuttingDown()) { g_latestInFlight.store(false, std::memory_order_release); return; }
            const lobby::LatestInfo info = lobby::LobbyClient::FetchLatest(masterUrl, 8000);
            // No record: the master has no released version, so no verdict; the plain identity label
            // stays rather than a fabricated "latest" line. An unreachable master keeps the last line.
            std::string line;
            LatestNote note;
            bool outdated = false;
            if (info.ok) ComposeLatest(info, &line, &note, &outdated);
            if (!line.empty()) {
                // The data, in English: `line` is composed in the player's language for the menu's label.
                UE_LOGI("session_manager: version check -- build b%d, master latest b%d '%s', note kind=%d tag='%s' "
                        "game='%s', outdated=%d", static_cast<int>(net::kProtocolVersion), info.proto,
                        info.mod.c_str(), static_cast<int>(note.kind), note.mod.c_str(), note.game.c_str(),
                        outdated ? 1 : 0);
                std::lock_guard<std::mutex> lk(g_latestMu);
                g_latestLine = line;
                g_latestOutdated = outdated;
                g_latestNote = note;
            }
        } catch (const std::exception& e) {
            UE_LOGW("session_manager: version check worker exception: %s", e.what());
        }
        g_latestInFlight.store(false, std::memory_order_release);
    }).detach();
}

std::string LatestVersionLine(bool* outdated) {
    std::lock_guard<std::mutex> lk(g_latestMu);
    if (outdated) *outdated = g_latestOutdated;
    return g_latestLine;
}

LatestNote GetLatestNote() {
    std::lock_guard<std::mutex> lk(g_latestMu);
    return g_latestNote;
}

void Refresh() {
    Client().RefreshAsync(slots::Selected().url, /*versionFilter=*/std::string());  // show all
}

uint64_t CopyRows(std::vector<lobby::LobbyRow>& out) {
    return Client().CopyRows(out);
}
uint64_t RowsGeneration() { return Client().Generation(); }

int FetchFailures() { return Client().ConsecutiveFailures(); }

uint64_t RowsDataGeneration() { return Client().DataGeneration(); }

bool RowsHaveData() { return Client().HasData(); }
size_t RowsListed() { return Client().Listed(); }

namespace {
// A host this build cannot start, refused before its lobby is announced or its world loads, with the code and
// the sentence on the host's status line (the hosting window paints it); `out` gets the refusal when given.
bool HostRefusedBySubstrate(net::Refusal* out = nullptr) {
    const net::Refusal r = SubstrateRefusal();
    if (r.code == net::EndReason::None) return false;
    if (out) *out = r;
    const auto& info = net::Describe(r.code);
    UE_LOGW("session_manager: HOST refused -- [%s] %s (%s)", info.id, info.text, r.detail.c_str());
    char status[384];
    l10n::Fmt(status, sizeof(status), l10n::T("Host failed [%1$s]: %2$s"), info.id, l10n::T(info.text));
    SetHostStatus(status, HostStatusKind::Failed);
    return true;
}

// The Config a host starts with, chosen from the master's answer to its announce. Hosting never
// depends on a reachable master (MTA precedent: the server runs regardless of the master list), so
// all three ways start a session: DIRECT hosts a plain LanDirect UDP listen on `port` (announced
// with that port: the master records conn="direct" and the announce's source address, and /v1/join
// hands joiners "ip:port"); AUTO with the announce ok takes the master's P2P Config; AUTO with no
// answer falls back to a LanDirect listen on `port`.
net::Config HostSessionConfig(const lobby::HostInfo& info, bool direct, uint16_t port) {
    if (!direct && info.ok) return LobbyP2PConfig(net::Role::Host, info);
    // AUTO with no answer from the master falls back to a LanDirect listen, unconditionally: a
    // joiner needs the host's `gen:` identity to dial a P2P host, that identity is published by
    // /v1/join alone, and nothing else writes net.host_identity, so an unlisted P2P host is
    // unreachable even with a healthy signaling server. LanDirect stays reachable with no master
    // alive, through the Join by address box that ships.
    net::Config cfg;
    cfg.role = net::Role::Host;
    cfg.topology = net::Topology::LanDirect;
    cfg.port = port;
    return cfg;
}
}  // namespace

void HostLobby(const std::string& name, const std::string& world, bool locked) {
    if (HostRefusedBySubstrate()) return;
    if (g_actionBusy.exchange(true)) { UE_LOGW("session_manager: action busy -- Host ignored"); return; }
    SetHostStatus(l10n::T("Starting..."));   // an accepted retry: the last attempt's failure is not this one's
    const std::string masterUrl = slots::Selected().url;
    std::thread([masterUrl, name, world, locked] {
        // An exception escaping a detached thread is std::terminate; the store(false) is outside
        // the try so g_actionBusy clears on every path.
        try {
            if (coop::shutdown::IsShuttingDown()) { g_actionBusy.store(false); return; }
            const lobby::HostInfo info =
                Announcer().Host(masterUrl, name, world, locked, /*listed=*/true, 8000);
            if (info.ok && !coop::shutdown::IsShuttingDown()) {
                const net::Config cfg = LobbyP2PConfig(net::Role::Host, info);
                QueueStart(cfg, 0);
                UE_LOGI("session_manager: HOST ready -- lobby=%s identity=%s (session boot = harness Tier 2)",
                        info.lobbyId.c_str(), info.hostIdentity.c_str());
            } else if (!info.ok) {
                UE_LOGW("session_manager: HostLobby failed (master announce)");
            }
        } catch (const std::exception& e) {
            UE_LOGW("session_manager: HostLobby worker exception: %s", e.what());
        }
        g_actionBusy.store(false);
    }).detach();
}

extern std::atomic<bool> g_listedState;  // defined below at SetListed (UI mirror)

void HostFromEnv(const std::string& name, const std::string& world, const net::Config& env) {
    if (HostRefusedBySubstrate()) return;
    if (g_actionBusy.exchange(true)) {
        UE_LOGW("session_manager: action busy -- env host NOT started");
        return;
    }
    const std::string masterUrl = slots::Selected().url;
    std::thread([masterUrl, name, world, env] {
        // An exception escaping a detached thread is std::terminate; the store(false) is outside
        // the try so g_actionBusy clears on every path.
        try {
            if (coop::shutdown::IsShuttingDown()) { g_actionBusy.store(false); return; }
            // The menu host's order: announce, then start from the answer. The env host is CREATED hidden unless the
            // dev row env_host_listed says otherwise (a script or test lobby never shows in the browser, not even for a
            // beat), and a P2P Config needs the signaling token only the answer brings.
            const bool direct = env.topology == net::Topology::LanDirect;
            const uint16_t port = env.port;
            const bool listed = coop::config::ResolveFlag(coop::config_registry::rows::env_host_listed);
            const lobby::HostInfo info =
                Announcer().Host(masterUrl, name, world,
                                 /*locked=*/!env.lobbyPassword.empty(), listed, 8000,
                                 direct ? static_cast<int>(port) : 0);
            if (coop::shutdown::IsShuttingDown()) { g_actionBusy.store(false); return; }
            // The env's own fields stay; the transport fields are the chosen Config's.
            const net::Config chosen = HostSessionConfig(info, direct, port);
            net::Config cfg = env;
            cfg.topology = chosen.topology;
            cfg.port = chosen.port;
            cfg.signalingUrl = chosen.signalingUrl;
            cfg.signalingToken = chosen.signalingToken;
            cfg.stunList = chosen.stunList;
            cfg.turnList = chosen.turnList;
            cfg.turnUser = chosen.turnUser;
            cfg.turnPass = chosen.turnPass;
            cfg.turnTtlS = chosen.turnTtlS;
            if (info.ok) {
                // Seed the UI mirror, or the scoreboard's "Show in server browser" tick reads the wrong way round.
                g_listedState.store(listed, std::memory_order_relaxed);
                char status[256];
                l10n::Fmt(status, sizeof(status), listed ? l10n::T("Hosting '%s' -- lobby listed")
                                                          : l10n::T("Hosting '%s' -- announced (hidden from list)"),
                          name.c_str());
                SetHostStatus(status);
                UE_LOGI("session_manager: env host announced %s -- lobby=%s world='%s'", listed ? "LISTED" : "HIDDEN",
                        lobby::LogId(info.lobbyId, listed).c_str(), world.c_str());
            } else {
                UE_LOGW("session_manager: env hidden announce failed (master unreachable) -- "
                        "hosting direct-only");
            }
            // Published LAST, as HostWithSave does: the harness drains it on its next play-loop pass.
            QueueStart(cfg, 0);
        } catch (const std::exception& e) {
            UE_LOGW("session_manager: env host worker exception -- host NOT started: %s", e.what());
            char status[384];
            l10n::Fmt(status, sizeof(status), l10n::T("Host failed: %s"), e.what());
            SetHostStatus(status, HostStatusKind::Failed);
        }
        g_actionBusy.store(false);
    }).detach();
}

bool HostWithSave(const SaveChoice& choice, const std::string& name, bool locked,
                  const std::string& password,
                  coop::session::HostMode mode, net::Refusal* refused) {
    if (refused) *refused = net::Refusal{};
    if (HostRefusedBySubstrate(refused)) return false;
    if (g_actionBusy.exchange(true)) { UE_LOGW("session_manager: action busy -- HostWithSave ignored"); return false; }
    SetHostStatus(l10n::T("Starting..."));   // an accepted retry: the last attempt's failure is not this one's
    const std::string masterUrl = slots::Selected().url;
    // The secret this session will require, resolved once and carried into whichever host path
    // runs: empty unless `locked`, so the caller's bool alone decides whether the lock has teeth.
    // The caller's string, not a re-read of the row it wrote (the config layer line-scans the ini
    // under a global mutex, file I/O the net thread must not do).
    std::string lobbyPw = locked ? password : std::string();
    // A lock with no secret is downgraded, not announced: the padlock in the browser is a promise,
    // so with nothing to check the session is honestly open and the player is told. The native flow
    // cannot reach this (its lock refuses to turn on without a password); the ImGui fallback's
    // checkbox and a hand-edited ini can.
    if (locked && lobbyPw.empty()) {
        UE_LOGW("session_manager: asked to host LOCKED with an EMPTY password -- hosting "
                "OPEN instead. A padlock nothing enforces is worse than no padlock: it "
                "tells the host they are protected.");
        SetHostStatus(l10n::T("No password is set, so this session is OPEN -- set one in the "
                              "hosting window's session settings."));
        locked = false;
    }
    using coop::session::Reachability;
    // Forced, not trusted: an unlisted brokered lobby is unreachable by anyone, so it is enforced
    // here rather than assumed of every caller.
    if (mode.reach == Reachability::Brokered) mode.listed = true;
    const bool directConnection = (mode.reach == Reachability::Direct);
    const bool hideFromBrowser  = !mode.listed;

    // A DIRECT session the master is never told about: nothing leaves the machine. This is also
    // what "LAN only" was, minus an accept filter that did the router's job (an unforwarded port is
    // local-only already), so there is no third connection type (coop/session/host_mode.h). The
    // announce is stashed; the scoreboard's "Show in server browser" performs it if the host asks.
    // No worker and no HTTP: a DIRECT Config is built from the listen port alone.
    if (directConnection && hideFromBrowser) {
        const uint16_t directPort = PlayerListenPort();
        net::Config cfg;
        cfg.role = net::Role::Host;
        cfg.topology = net::Topology::LanDirect;
        cfg.port = directPort;
        {
            std::lock_guard<std::mutex> lk(g_pendHostMu);
            cfg.lobbyPassword = lobbyPw;
            g_pendingHost.cfg = cfg;
            g_pendingHost.save = choice;
            g_pendingHost.listed = false;
            g_hasPendingHost = true;
        }
        g_listedState.store(false, std::memory_order_relaxed);
        g_hostIsDirect.store(true, std::memory_order_relaxed);
        ArmDeferredAnnounce(masterUrl, name, choice.newGame ? choice.newName : choice.slot,
                            locked, static_cast<int>(directPort));
        // Through the same builder as the two fallback lines, so the deliberately unlisted
        // configuration gets the same password wording.
        SetHostStatus(UnlistedDirectStatus(UnlistedWhy::HiddenByChoice, name, locked, directPort),
                      HostStatusKind::Unlisted);
        UE_LOGI("session_manager: hosting DIRECT/HIDDEN '%s' port=%u -- NOT announced (the "
                "master is never told; the scoreboard's Show-in-browser tick announces it "
                "later if the host asks)", name.c_str(), directPort);
        g_actionBusy.store(false);
        return true;
    }
    // `hideFromBrowser` is not captured: the only branch that reads it returned above, before this
    // worker exists.
    std::thread([masterUrl, choice, name, locked, directConnection, lobbyPw] {
        // An exception escaping a detached thread is std::terminate; the store(false) is outside
        // the try so g_actionBusy clears on every path.
        try {
            if (coop::shutdown::IsShuttingDown()) { g_actionBusy.store(false); return; }
            // Hosting never depends on a reachable master: the announce lists the lobby and
            // collects the master-issued signaling and TURN (a P2P lobby's; a DIRECT one gets none),
            // but the boot is queued either way (a DIRECT pick: a DIRECT listen, listed when the announce
            // is ok; AUTO with the announce ok: the master's P2P Config, listed; AUTO with it failed: a
            // DIRECT listen, unlisted but in-game). MTA precedent: the server runs regardless of the
            // master list.
            // The harness loads the world, then starts.
            const std::string world = choice.newGame ? choice.newName : choice.slot;
            // DIRECT announces its listen port, AUTO the P2P lobby; an unreachable master blocks
            // neither (HostSessionConfig chooses the Config from the answer).
            const uint16_t directPort = PlayerListenPort();
            const lobby::HostInfo info =
                Announcer().Host(masterUrl, name, world, locked, /*listed=*/true,
                                 8000, directConnection ? static_cast<int>(directPort) : 0);
            if (coop::shutdown::IsShuttingDown()) { g_actionBusy.store(false); return; }

            net::Config cfg = HostSessionConfig(info, directConnection, directPort);
            const bool listed = info.ok;
            // Seed the scoreboard mirror; a hidden DIRECT lobby never reaches this worker.
            g_listedState.store(listed, std::memory_order_relaxed);
            // Derived from the transport actually configured, not from the player's pick: an AUTO
            // host whose master was unreachable fell back to a DIRECT listen in HostSessionConfig, and this
            // flag chooses the hide semantics (retract via /v1/leave, or clear the visibility
            // flag).
            g_hostIsDirect.store(cfg.topology == net::Topology::LanDirect,
                                 std::memory_order_relaxed);
            if (listed) {
                // Arm the deferral even though we just announced: hiding a DIRECT lobby retracts it
                // (/v1/leave), so a Hide then Show cycle needs something to re-announce from. AUTO
                // stays un-hideable at host time: the master is a relay game's only rendezvous.
                if (directConnection)
                    ArmDeferredAnnounce(masterUrl, name, world, locked,
                                        static_cast<int>(directPort));
                char status[256];
                if (directConnection)
                    l10n::Fmt(status, sizeof(status),
                              l10n::T("Hosting '%1$s' (open port) -- listed; forward UDP port %2$u to this PC"),
                              name.c_str(), static_cast<unsigned>(directPort));
                else
                    l10n::Fmt(status, sizeof(status), l10n::T("Hosting '%s' -- lobby listed"), name.c_str());
                SetHostStatus(status);
                UE_LOGI("session_manager: HOST-WITH-SAVE ready (LISTED, %s) -- lobby=%s %s='%s'",
                        directConnection ? "DIRECT" : "P2P",
                        info.lobbyId.c_str(), choice.newGame ? "newGame" : "slot", world.c_str());
            } else if (directConnection) {
                SetHostStatus(UnlistedDirectStatus(UnlistedWhy::MasterUnreachableDirect, name, locked, directPort),
                              HostStatusKind::Unlisted);
                UE_LOGW("session_manager: HOST-WITH-SAVE ready (DIRECT, UNLISTED -- master '%s' unreachable, port %u)",
                        slots::LogName(masterUrl).c_str(), static_cast<unsigned>(directPort));
            } else {
                // The line describes what happened: a DIRECT listen, joinable by address.
                SetHostStatus(UnlistedDirectStatus(UnlistedWhy::MasterUnreachableListen, name, locked, directPort),
                              HostStatusKind::Unlisted);
                UE_LOGW("session_manager: HOST-WITH-SAVE ready (UNLISTED -- master '%s' unreachable) "
                        "-- fell back to a DIRECT listen on port %u so the session stays joinable",
                        slots::LogName(masterUrl).c_str(), static_cast<unsigned>(directPort));
            }
            // Published LAST: the harness takes the pending host on its next tick and may refuse
            // it before the world loads (harness/world_boot.cpp), withdrawing the lobby and
            // everything written above; a write after the publish could land after that and
            // outlive it (a refused host told it is hosting, a withdrawn lobby kept as ours).
            {
                std::lock_guard<std::mutex> lk(g_pendHostMu);
                cfg.lobbyPassword = lobbyPw;
                g_pendingHost.cfg = cfg;
                g_pendingHost.save = choice;
                g_pendingHost.listed = listed;
                g_hasPendingHost = true;
            }
        } catch (const std::exception& e) {
            UE_LOGW("session_manager: HostWithSave worker exception: %s", e.what());
            char status[384];
            l10n::Fmt(status, sizeof(status), l10n::T("Host failed: %s"), e.what());
            SetHostStatus(status, HostStatusKind::Failed);
            // Drop the host-boot cover the picker raised, or the spinner hangs until the harness's
            // world-load timeout (~30 s), the wrong message for an HTTP throw; Reset() re-shows the
            // menu and the harness re-surfaces the browser.
            if (!coop::shutdown::IsShuttingDown()) {
                EndHostedLobby();            // /leave + stop heartbeat (worker-safe)
                coop::join_progress::Reset();
            }
        }
        g_actionBusy.store(false);
    }).detach();
    return true;  // accepted -- the picker raises the host-boot cover + closes
}


// The lobby's listed state, mirrored for the UI (the scoreboard's toggle renders it; HostWithSave
// seeds it, SetListed flips it). True with no lobby.
std::atomic<bool> g_listedState{true};

// Serialises listing transitions: every branch either blocks (Announcer::Host is up to four
// POSTs of 8 s each; Stop joins the heartbeat thread and POSTs /v1/leave) or depends on
// Announcer().active(). The branch is decided inside the worker under this mutex, so an un-tick followed by a re-tick
// sees the state the retract actually left.
std::mutex g_listingMu;

void SetListed(bool listed) {
    g_listedState.store(listed, std::memory_order_relaxed);  // the UI mirror, immediately
    // Everything else on a worker: the scoreboard calls this on the game thread, and
    // lobby_announcer.h says Stop() must not run there.
    std::thread([listed] {
        if (coop::shutdown::IsShuttingDown()) return;
        std::lock_guard<std::mutex> lk(g_listingMu);
        try {
            // Show: if nothing was ever announced (a hidden DIRECT host), the tick is the announce;
            // there is no record for /v1/visibility to flip.
            if (listed && !Announcer().active()) {
                DeferredAnnounce d;
                if (!PeekDeferredAnnounce(d)) {
                    UE_LOGW("session_manager: Show ticked but nothing is armed to announce "
                            "-- no lobby is being hosted");
                    return;
                }
                const lobby::HostInfo info = Announcer().Host(
                    d.masterUrl, d.name, d.world, d.locked, /*listed=*/true, 8000, d.directPort);
                if (!info.ok) {
                    UE_LOGW("session_manager: deferred announce FAILED (master unreachable) "
                            "-- the lobby stays hidden and joinable by IP");
                    g_listedState.store(false, std::memory_order_relaxed);
                    SetHostStatus(l10n::T("Could not list the game -- the server list is unreachable. "
                                          "Friends can still use Join by address."));
                    return;
                }
                UE_LOGI("session_manager: deferred announce done -- lobby=%s is now listed "
                        "(the master learns this host's address at THIS moment, not at host "
                        "time)", info.lobbyId.c_str());
                return;
            }

            // Hide: /v1/visibility clears a flag while the heartbeat keeps the record, address
            // included, refreshed every 30 s. A DIRECT lobby is retracted instead and re-armed for
            // a later Show; a P2P lobby cannot be, since the master is its only rendezvous, and the
            // flag is the honest limit there.
            if (!listed && g_hostIsDirect.load(std::memory_order_relaxed) &&
                Announcer().active()) {
                DeferredAnnounce d;
                const bool rearm = PeekDeferredAnnounce(d);
                Announcer().Stop();       // POST /v1/leave + stop the heartbeat: record GOES
                if (rearm) ArmDeferredAnnounce(d.masterUrl, d.name, d.world, d.locked,
                                               d.directPort);
                UE_LOGI("session_manager: DIRECT lobby retracted (/v1/leave) -- the master no "
                        "longer holds a record for it%s",
                        rearm ? "; re-armed for a later Show" : "");
                return;
            }

            Announcer().SetListed(listed);
        } catch (const std::exception& e) {
            UE_LOGW("session_manager: listing transition worker exception: %s", e.what());
        }
    }).detach();
}

bool ListedState() { return g_listedState.load(std::memory_order_relaxed); }

void SetPlayerCountSource(int (*fn)()) {
    // Announcer() lives for the process and the setter only stores the pointer, so installing it
    // before any lobby exists is correct.
    Announcer().SetPlayerCountFn(fn);
}

void SetLinksSource(net::lobby::LobbyLinks (*fn)()) { Announcer().SetLinksFn(fn); }

void SetFactsSource(net::lobby::LobbyFacts (*facts)(), void (*prepare)()) { Announcer().SetFactsFns(facts, prepare); }

void RequestLobbyBeat() { Announcer().RequestBeat(); }

uint64_t RequestedBeatsSent() { return Announcer().RequestedBeatsSent(); }

net::lobby::AnsweredBeat LastAnsweredBeat() { return Announcer().LastAnsweredBeat(); }

void EndHostedLobby() {
    // Clear the host-side lobby state before the blocking delist: Stop() blocks up to ~13 s, and a
    // re-host landing inside that window writes fresh pending state a post-Stop clear would wipe.
    {
        std::lock_guard<std::mutex> lk(g_pendHostMu);
        g_hasPendingHost = false;
    }
    g_listedState.store(true, std::memory_order_relaxed);  // back to the no-lobby default
    g_hostIsDirect.store(false, std::memory_order_relaxed);
    DisarmDeferredAnnounce();  // the lobby is over; a stale deferral must not outlive it
                               // and re-announce a world nobody is hosting any more
    Announcer().Stop();  // POST /v1/leave + stop the heartbeat thread (kills the listing)
    coop::net::announce_facts::EndHosting();  // after the last beat: the next hosting starts from an empty snapshot
    UE_LOGI("session_manager: EndHostedLobby -- lobby retired (/leave + heartbeat stopped)");
}

bool TakePendingStart(net::Config& out, uint32_t* worldGeneration) {
    std::lock_guard<std::mutex> lk(g_pendMu);
    if (!g_hasPending) return false;
    out = g_pending;
    if (worldGeneration) *worldGeneration = g_pendingGeneration;
    g_hasPending = false;
    return true;
}

bool TakePendingHostWithSave(PendingHost& out) {
    std::lock_guard<std::mutex> lk(g_pendHostMu);
    if (!g_hasPendingHost) return false;
    out = g_pendingHost;
    g_hasPendingHost = false;
    return true;
}

}  // namespace coop::session_manager
