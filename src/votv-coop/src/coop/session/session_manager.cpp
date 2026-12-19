// coop/session/session_manager.cpp -- the session actions behind the menus: the update check, the version gate, the nickname, the
// lobby list and the env host's hand-off to host_start (the status line, the listing and the pending start are
// coop/session/host_state). The join lane is session_join.cpp. Master-server HTTP runs on detached workers.

#include "coop/session/session_manager.h"
#include "coop/game_build/game_build.h"

#include "coop/session/host_state.h"  // the status line, the action latch, the announcer, the start hand-off

#include "coop/build_trust/build_trust.h"  // StatusSuffix -- "(unofficial build)" on the label
#include "coop/config/config.h"           // ResolveFlag -- the env host's env_host_listed row
#include "coop/config/config_registry.h"  // T7: the my-name default constant
#include "coop/net/lobby_announcer.h"
#include "coop/net/master_slots.h"  // which master a new lobby, the list and the update check use
#include "coop/net/protocol.h"  // kProtocolVersion (the b<N> build rev), kDefaultPort
#include "coop/session/host_start.h"
#include "coop/session/shutdown.h"
#include "coop/text/utf8_codec.h"
#include "coop/version.h"  // kGameTarget -- the game half of the Paper-pair identity (CMake-generated)
#include "l10n/l10n.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"

#include <algorithm>
#include <windows.h>

#include <exception>

#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>

namespace coop::session_manager {

// What the host lane shares with the host start and the join lane lives in host_state.
using coop::host_state::Announcer;

namespace {

namespace net = coop::net;
namespace lobby = coop::net::lobby;
namespace slots = coop::net::master_slots;


// Leaked process-lifetime singletons: no thread join runs at static destruction or DLL unload
// (coop/session/shutdown.h forbids join-from-teardown, a loader-lock deadlock), and the detached
// HTTP workers' captures stay valid for the process life.
lobby::LobbyClient& Client() { static auto* c = new lobby::LobbyClient(); return *c; }

// The nickname's mutex.
std::mutex g_cfgMu;
// The nickname default comes from the shared registry constant.
std::string g_nickname = coop::config_registry::kMyNameDefault;  // local display nickname (seeded from config; browser overwrites)

}  // namespace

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

void HostFromEnv(const std::string& name, const std::string& world, const net::Config& env) {
    // On the game thread: the start names the host slot and reads the world's generation there. The env host's lobby is
    // created HIDDEN unless the dev row env_host_listed says otherwise (a script or test lobby never shows in the browser,
    // not even for a beat; joiners connect by address or, with the row, through the browser).
    const bool listed = coop::config::ResolveFlag(coop::config_registry::rows::env_host_listed);
    ue_wrap::game_thread::Post([name, world, env, listed] {
        coop::host_start::StartHostingWorld(coop::text::FromUtf8Lossy(world.data(), world.size()), name, listed,
                                            /*locked=*/!env.lobbyPassword.empty(), env.lobbyPassword,
                                            /*direct=*/env.topology == net::Topology::LanDirect, /*announceHidden=*/true);
    });
}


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


}  // namespace coop::session_manager
